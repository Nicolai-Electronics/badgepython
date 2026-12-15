/*
 * The MicroPython REPL task.
 *
 * This is the standard MicroPython REPL, the same one the esp32/rp2/stm32
 * ports use: upstream's shared/runtime/pyexec.c (friendly REPL, raw REPL,
 * paste and raw-paste modes) and shared/readline/readline.c (line editing,
 * history, tab completion, auto-indent), wrapped in a soft-reset loop like
 * ports/esp32/main.c. Console I/O comes from port/mphal_console.c.
 *
 * The embed port's mp_embed_init()/mp_embed_deinit() aren't used, since we
 * need the steps they bundle (stack/GC/runtime init) individually to set up
 * the stack limit and sys.path, and to run finalisers on soft reset.
 */

#include "mp_repl.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "py/cstack.h"
#include "py/gc.h"
#include "py/mphal.h"
#include "py/runtime.h"
#include "shared/readline/readline.h"
#include "shared/runtime/pyexec.h"

#include "display_console.h"
#include "port_path.h"

static const char *TAG = "mp_repl";

// GC heap used by the MicroPython runtime. Reused (re-initialised) on every
// soft reset. In PSRAM (allocated once, when the task starts) when
// CONFIG_MICROPYTHON_GC_HEAP_IN_PSRAM is set, otherwise in internal RAM.
#if CONFIG_MICROPYTHON_GC_HEAP_IN_PSRAM
#define MP_REPL_GC_HEAP_FALLBACK_SIZE (65536)
static uint8_t *mp_repl_gc_heap      = NULL;
static size_t   mp_repl_gc_heap_size = 0;
#else
static uint8_t  mp_repl_gc_heap[CONFIG_MICROPYTHON_GC_HEAP_SIZE];
static size_t   mp_repl_gc_heap_size = sizeof(mp_repl_gc_heap);
#endif

// Set by mp_repl_start_module(): extra sys.path entries and the module to
// run instead of /int/boot.py and /int/main.py (NULL: start normally). The
// strings are copies, so the caller's don't need to outlive the call.
#define MP_REPL_MAX_EXTRA_PATHS (8)
static char  *mp_repl_extra_paths[MP_REPL_MAX_EXTRA_PATHS];
static size_t mp_repl_num_extra_paths = 0;
static char  *mp_repl_module          = NULL;

// Imports (and so runs) `module`: a package directory runs its
// __init__.py. Like pyexec_file(), Ctrl-C raises KeyboardInterrupt while it
// runs, an uncaught exception is printed, and SystemExit (sys.exit()) asks
// for a soft reset. Returns the same values as pyexec_file().
static int mp_repl_exec_module(const char *module) {
    int       ret = 1;
    nlr_buf_t nlr;
    mp_hal_set_interrupt_char(CHAR_CTRL_C);
    if (nlr_push(&nlr) == 0) {
        mp_import_name(qstr_from_str(module), mp_const_none, MP_OBJ_NEW_SMALL_INT(0));
        mp_hal_set_interrupt_char(-1);
        mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS);
        nlr_pop();
    } else {
        mp_hal_set_interrupt_char(-1);
        mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_CLEAR_EXCEPTIONS);
        mp_obj_t exc = MP_OBJ_FROM_PTR(nlr.ret_val);
        if (mp_obj_is_subclass_fast(MP_OBJ_FROM_PTR(mp_obj_get_type(exc)), MP_OBJ_FROM_PTR(&mp_type_SystemExit))) {
            ret = PYEXEC_FORCED_EXIT;
        } else {
            mp_obj_print_exception(&mp_plat_print, exc);
            ret = 0;
        }
    }
    return ret;
}

const char *mp_port_app_version(void) {
    // The application version (PROJECT_VER: version.txt, or `git describe`)
    // rather than the MicroPython version (that one is in sys.version), with
    // a "v" in front unless it already starts with one.
    static char version[40];
    if (version[0] == '\0') {
        const esp_app_desc_t *app_description = esp_app_get_description();
        snprintf(version, sizeof(version), "%s%s", app_description->version[0] == 'v' ? "" : "v",
                 app_description->version);
    }
    return version;
}

void mp_port_print_banner(void) {
    char banner[96];
    snprintf(banner, sizeof(banner), "BadgePython %s for %s\r\n", mp_port_app_version(), MICROPY_HW_BOARD_NAME);
    mp_hal_stdout_tx_str(banner);
}

// Used to silence ESP_LOG output while the raw REPL is active: log lines
// from other tasks would otherwise corrupt the raw REPL protocol stream that
// tools like mpremote and pyboard.py parse (same as the upstream esp32 port).
static int vprintf_null(const char *format, va_list ap) {
    (void)format;
    (void)ap;
    return 0;
}

static void mp_repl_task(void *arg) {
    (void)arg;

    // Everything below this point on the stack belongs to MicroPython: use
    // it as the top of the stack for the GC's root scan and the recursion
    // limit (MICROPY_STACK_CHECK).
    uintptr_t sp = (uintptr_t)esp_cpu_get_sp();
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
    uintptr_t stack_start = (uintptr_t)xTaskGetStackStart(NULL);
#else
    uintptr_t stack_start = (uintptr_t)pxTaskGetStackStart(NULL);
#endif
    size_t stack_size = sp - stack_start;

#if CONFIG_MICROPYTHON_GC_HEAP_IN_PSRAM
    mp_repl_gc_heap_size = CONFIG_MICROPYTHON_GC_HEAP_SIZE;
    mp_repl_gc_heap      = heap_caps_malloc(mp_repl_gc_heap_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (mp_repl_gc_heap == NULL) {
        ESP_LOGW(TAG, "Not enough PSRAM for a %u byte heap, using %u bytes of internal RAM",
                 (unsigned)mp_repl_gc_heap_size, (unsigned)MP_REPL_GC_HEAP_FALLBACK_SIZE);
        mp_repl_gc_heap_size = MP_REPL_GC_HEAP_FALLBACK_SIZE;
        mp_repl_gc_heap      = heap_caps_malloc(mp_repl_gc_heap_size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (mp_repl_gc_heap == NULL) {
        ESP_LOGE(TAG, "Failed to allocate the MicroPython heap");
        vTaskDelete(NULL);
    }
#endif

    for (;;) {
        mp_cstack_init_with_top((void *)sp, stack_size);
        gc_init(mp_repl_gc_heap, mp_repl_gc_heap + mp_repl_gc_heap_size);
        mp_init();

        // mp_init() starts sys.path as ['', '.frozen'] (frozen modules, see
        // components/python/manifest.py). Directories given to
        // mp_repl_start_module() go right after '', so an app's own modules
        // take precedence over the frozen ones. The internal FAT filesystem
        // is mounted at /int (see main/main.c): make modules there (and in
        // /int/lib, like /lib on upstream ports) importable without having to
        // change sys.path first.
        for (size_t i = 0; i < mp_repl_num_extra_paths; i++) {
            mp_obj_t insert[4];
            mp_load_method(mp_sys_path, MP_QSTR_insert, insert);
            insert[2] = MP_OBJ_NEW_SMALL_INT(1 + i);
            insert[3] = mp_obj_new_str_from_cstr(mp_repl_extra_paths[i]);
            mp_call_method_n_kw(2, 0, insert);
        }
        mp_obj_list_append(mp_sys_path, MP_OBJ_NEW_QSTR(MP_QSTR__slash_int));
        mp_obj_list_append(mp_sys_path, MP_OBJ_NEW_QSTR(MP_QSTR__slash_int_slash_lib));

        // Every (soft) boot starts in the root directory (see os.chdir()).
        mp_port_path_setcwd("/");
#if CONFIG_MICROPYTHON_DISPLAY_CONSOLE
        // ... and with the REPL console on the display.
        mp_display_console_show();
#endif

        readline_init0();

        int ret = 0;
        if (mp_repl_module != NULL) {
            // Started with mp_repl_start_module(): run that module instead of
            // boot.py and main.py (again after every soft reset, like
            // main.py), then continue with the REPL.
            if (pyexec_mode_kind == PYEXEC_MODE_FRIENDLY_REPL) {
                ret = mp_repl_exec_module(mp_repl_module);
                if (ret & PYEXEC_FORCED_EXIT) {
                    goto soft_reset_exit;
                }
            }
        } else {
            // Run boot.py and then main.py, like upstream ports. main.py is
            // skipped if boot.py raised an exception, and when a tool such as
            // mpremote soft-resets from the raw REPL.
            ret = pyexec_file_if_exists("/int/boot.py");
            if (ret & PYEXEC_FORCED_EXIT) {
                goto soft_reset_exit;
            }
            if (pyexec_mode_kind == PYEXEC_MODE_FRIENDLY_REPL && ret != 0) {
                ret = pyexec_file_if_exists("/int/main.py");
                if (ret & PYEXEC_FORCED_EXIT) {
                    goto soft_reset_exit;
                }
            }
        }

        for (;;) {
            if (pyexec_mode_kind == PYEXEC_MODE_RAW_REPL) {
                vprintf_like_t vprintf_log = esp_log_set_vprintf(vprintf_null);
                ret = pyexec_raw_repl();
                esp_log_set_vprintf(vprintf_log);
            } else {
                ret = pyexec_friendly_repl();
            }
            if (ret != 0) {
                // Ctrl-D or sys.exit(): soft reset.
                break;
            }
        }

    soft_reset_exit:
        // Run finalisers (e.g. close files left open) before the heap goes.
        gc_sweep_all();
        mp_hal_stdout_tx_str("MPY: soft reboot\r\n");
        mp_deinit();
    }
}

void mp_repl_start(void) {
    mp_hal_console_init();
#if CONFIG_MICROPYTHON_DISPLAY_CONSOLE
    mp_display_console_init();
#endif

    BaseType_t res = xTaskCreate(mp_repl_task, "mp_repl", CONFIG_MICROPYTHON_TASK_STACK_SIZE, NULL,
                                 CONFIG_MICROPYTHON_TASK_PRIORITY, NULL);
    if (res != pdPASS) {
        ESP_LOGE(TAG, "Failed to create MicroPython REPL task");
    }
}

bool mp_repl_start_module(const char *const *paths, size_t num_paths, const char *module) {
    if (module == NULL || num_paths > MP_REPL_MAX_EXTRA_PATHS || (num_paths > 0 && paths == NULL)) {
        ESP_LOGE(TAG, "Invalid arguments for mp_repl_start_module()");
        return false;
    }
    for (size_t i = 0; i < num_paths; i++) {
        mp_repl_extra_paths[i] = strdup(paths[i]);
        if (mp_repl_extra_paths[i] == NULL) {
            ESP_LOGE(TAG, "Out of memory");
            return false;
        }
    }
    mp_repl_num_extra_paths = num_paths;
    mp_repl_module          = strdup(module);
    if (mp_repl_module == NULL) {
        ESP_LOGE(TAG, "Out of memory");
        return false;
    }
    mp_repl_start();
    return true;
}
