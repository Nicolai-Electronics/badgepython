/*
 * MicroPython configuration for the "embed" port, as used by the ESP-IDF
 * `python` component (see components/python/CMakeLists.txt).
 *
 * This file is intentionally kept in components/python/port (outside of the
 * generated components/python/micropython directory) so that it survives
 * regeneration by build_python.sh.
 */

// Include common MicroPython embed configuration (provided by the embed port).
#include <port/mpconfigport_common.h>

// Use the "core features" level as a starting point and tune individual
// options below. This gives a reasonably capable interactive interpreter
// without pulling in features that need extra porting work (filesystem,
// networking, threading, etc).
#define MICROPY_CONFIG_ROM_LEVEL (MICROPY_CONFIG_ROM_LEVEL_CORE_FEATURES)

// Compiler and runtime.
#define MICROPY_ENABLE_COMPILER (1)
#define MICROPY_ENABLE_GC       (1)
#define MICROPY_PY_GC           (1)

// The generic GC root-scanning helper has no native register-capture
// support for Xtensa (ESP32), so use its portable setjmp()-based fallback.
#define MICROPY_GCREGS_SETJMP (1)

// The Xtensa-specific non-local-return (exception) implementation uses a
// short-range "j" jump instruction that can't always reach across a large
// ESP-IDF binary; use the portable setjmp()-based implementation instead.
#define MICROPY_NLR_SETJMP (1)

// Use arbitrary precision integers and single precision floats, like a
// regular MicroPython build would.
#define MICROPY_LONGINT_IMPL (MICROPY_LONGINT_IMPL_MPZ)
#define MICROPY_FLOAT_IMPL   (MICROPY_FLOAT_IMPL_FLOAT)

// Keep source line information for tracebacks and enable normal (not
// terse/minimal) error messages, which is much friendlier on a REPL.
#define MICROPY_ENABLE_SOURCE_LINE (1)
#define MICROPY_ERROR_REPORTING   (MICROPY_ERROR_REPORTING_NORMAL)

// Provides mp_repl_continue_with_input(), used to detect multi-line
// statements (e.g. "if ...:") so the REPL can show a continuation prompt.
#define MICROPY_HELPER_REPL (1)

// The "sys" module is handy to have available on the REPL (sys.exit(),
// sys.platform, etc). sys.stdin/stdout/stderr are enabled in the
// workstream A (REPL) block below.
#define MICROPY_PY_SYS          (1)
#define MICROPY_PY_SYS_PLATFORM "esp-idf"

// Frozen Python modules (components/python/manifest.py, compiled into
// micropython/port/frozen_content.c by build_python.sh). The build passes the
// same settings on the command line while generating the package, hence the
// #ifndef guards.
#ifndef MICROPY_MODULE_FROZEN_MPY
#define MICROPY_MODULE_FROZEN_MPY (1)
#endif
#ifndef MICROPY_MODULE_FROZEN_STR
#define MICROPY_MODULE_FROZEN_STR (1)
#endif
#ifndef MICROPY_QSTR_EXTRA_POOL
#define MICROPY_QSTR_EXTRA_POOL mp_qstr_frozen_const_pool
#endif

// json and binascii, used by the frozen "requests" package, which also
// needs memoryview (to read response bodies). bytes.hex()/bytes.fromhex()
// are commonly used next to binascii. All of these are off at the
// CORE_FEATURES level.
#define MICROPY_PY_JSON                (1)
#define MICROPY_PY_BINASCII            (1)
#define MICROPY_PY_BUILTINS_MEMORYVIEW (1)
#define MICROPY_PY_BUILTINS_BYTES_HEX  (1)

// The "tls" module (extmod/modtls_mbedtls.c), on top of ESP-IDF's mbedTLS
// component, like the upstream esp32 port. Used by the frozen "ssl" and
// "requests" packages (https:// URLs).
#define MICROPY_PY_SSL      (1)
#define MICROPY_SSL_MBEDTLS (1)

// ---- Workstream B: radio + sockets ----
// The esp32 port's "network" module (and the generic extmod/modsocket.c
// that goes with it) is not used: WiFi is managed by our own "radio" module
// (modules/modradio.c), and "socket" is a port of the esp32 port's lwIP BSD
// socket module (modules/modsocket.c), which doesn't depend on "network".
#define MICROPY_PY_NETWORK (0)
// select.poll()/select.select() (extmod/modselect.c), built on the stream
// MP_STREAM_POLL ioctl, which socket objects implement.
#define MICROPY_PY_SELECT        (1)
#define MICROPY_PY_SELECT_SELECT (1)
// The errno module, so code can compare OSError.errno against
// errno.ETIMEDOUT, errno.EAGAIN etc. (MicroPython uses the system errno
// values, i.e. the ones lwIP/newlib return, see MICROPY_USE_INTERNAL_ERRNO).
#define MICROPY_PY_ERRNO (1)
// Lets built-in modules have an __init__() that runs on first import;
// socket uses it to make sure the lwIP core is initialised.
#define MICROPY_MODULE_BUILTIN_INIT (1)
// ---- end Workstream B ----

// Filesystem access. We deliberately do *not* enable the generic
// extmod/vfs.c mount-table layer (MICROPY_VFS=0): ESP-IDF already exposes a
// single, flat POSIX filesystem (newlib + esp_vfs), with "/int" mounted as a
// real path by the application (see main/main.c), so there is nothing to
// mount/dispatch between. Instead we enable just the posix file-object
// implementation (extmod/vfs_posix_file.c, via MICROPY_VFS_POSIX) and the
// posix lexer/reader (py/reader.c, via MICROPY_READER_POSIX), and the port
// provides mp_builtin_open()/mp_import_stat() (see port/port_stubs.c) that
// call straight into these, bypassing the VFS mount layer entirely. This
// means open()/import use the real ESP-IDF POSIX calls (open/read/write/
// close/lseek) directly, so paths like "/int/hello.txt" just work.
#define MICROPY_PY_IO       (1)
#define MICROPY_PY_OS       (0)
#define MICROPY_VFS         (0)
#define MICROPY_VFS_POSIX   (1)
#define MICROPY_READER_POSIX (1)

// vfs_posix_file.c's file objects use a finaliser (__del__) to close their
// fd if a script forgets to call close() explicitly.
#define MICROPY_ENABLE_FINALISER (1)

// extmod/vfs_posix_file.c (used for MICROPY_VFS_POSIX above) needs this
// macro to retry syscalls interrupted by EINTR; the generated port's
// mphalport.h (components/python/micropython/port/mphalport.h) does not
// define it, so provide our own minimal version here. ESP-IDF/newlib does
// not use signals the way a desktop OS does, but syscalls can still return
// EINTR in principle, so keep the retry loop for correctness.
#include <errno.h>
#define MP_HAL_RETRY_SYSCALL(ret, syscall, raise) \
    { \
        for (;;) { \
            ret = (syscall); \
            if (ret == -1) { \
                int err = errno; \
                if (err == EINTR) { \
                    continue; \
                } \
                raise; \
            } \
            break; \
        } \
    }

// The scheduler runs micropython.schedule() callbacks (e.g. from input hooks)
// and delivers asynchronous exceptions such as KeyboardInterrupt.
#define MICROPY_ENABLE_SCHEDULER (1)

// Periodically give up the CPU while the VM is running, so that long-running
// MicroPython code (e.g. a "while True: ..." loop that never itself calls
// time.sleep()/sleep_ms()) can't starve other FreeRTOS tasks.
//
// This uses vTaskDelay(), not taskYIELD(): FreeRTOS's preemptive scheduler
// already round-robins same-priority ready tasks and always preempts for
// higher-priority ones, with no help needed from us (that's why the REPL
// task's default priority, Kconfig MICROPYTHON_TASK_PRIORITY, is kept low -
// it lets that happen naturally). But neither preemption nor taskYIELD()
// can ever give the CPU to a *lower*-priority task - including the FreeRTOS
// idle task, which always runs at priority 0 and must get some CPU time
// (it reclaims deleted tasks' memory, can feed the watchdog, etc). The only
// way to let a strictly lower-priority task run is for this task to
// actually block for a moment, which is what vTaskDelay() does.
//
// MICROPY_VM_HOOK_LOOP runs after every jump opcode (i.e. on every loop
// iteration), so the counter below only actually delays every
// MICROPY_VM_HOOK_COUNT iterations, to keep the overhead of this low.
//
// NO_QSTR is defined while build_python.sh/embed.mk runs its host-side qstr
// extraction pass (see py/mkrules.mk), which preprocesses this header with
// a plain host gcc - ESP-IDF's FreeRTOS headers aren't on that pass's
// include path (and aren't needed, since it only preprocesses this header,
// it doesn't actually compile/link anything). __has_include() lets this
// work across both that host-side pass and the other code-generation pass
// in py/py.mk that doesn't define NO_QSTR either, without hardcoding a list
// of which passes do.
#if __has_include("freertos/FreeRTOS.h")
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define MICROPY_VM_HOOK_COUNT (128)
#define MICROPY_VM_HOOK_INIT  static unsigned vm_hook_divisor = MICROPY_VM_HOOK_COUNT;
#define MICROPY_VM_HOOK_LOOP \
    if (--vm_hook_divisor == 0) { \
        vm_hook_divisor = MICROPY_VM_HOOK_COUNT; \
        vTaskDelay(1); \
    }
#define MICROPY_VM_HOOK_RETURN MICROPY_VM_HOOK_LOOP

// Used by mp_event_wait_ms()/mp_event_wait_indefinite() (e.g. in select.poll
// and socket timeouts): block for a tick instead of busy-waiting.
#define MICROPY_INTERNAL_WFE(TIMEOUT_MS) vTaskDelay(1)
#endif // __has_include("freertos/FreeRTOS.h")

// ---- Workstream C: bsp power/input/orientation ----

// The bsp module's input task (modules/modbsp_input.c) is a separate
// FreeRTOS task, not the MicroPython task, and calls mp_sched_schedule()
// from there. The
// scheduler protects its queue with MICROPY_BEGIN/END_ATOMIC_SECTION, which
// default to no-ops, so make them a real FreeRTOS critical section (a
// spinlock, since both ESP32 and ESP32-P4 are dual core), as upstream's
// ports/esp32 does. Also needed by anything else that schedules callbacks
// or raises KeyboardInterrupt from another task. mp_atomic_mux is defined
// in port/mpatomic_esp.c.
#if __has_include("freertos/FreeRTOS.h")
#include "freertos/FreeRTOS.h"
extern portMUX_TYPE mp_atomic_mux;
static inline unsigned int mp_begin_atomic_section(void) {
    portENTER_CRITICAL(&mp_atomic_mux);
    return 0;
}
static inline void mp_end_atomic_section(unsigned int state) {
    (void)state;
    portEXIT_CRITICAL(&mp_atomic_mux);
}
#define MICROPY_BEGIN_ATOMIC_SECTION()     mp_begin_atomic_section()
#define MICROPY_END_ATOMIC_SECTION(state)  mp_end_atomic_section(state)
#endif

// The bsp input task and its queues outlive a soft reset
// (mp_deinit()/mp_init()), but the Python listeners stored in a root pointer
// don't. mod_bsp_input_vm_init() starts the task on the first mp_init() and
// resets the input state on every VM (re)start; mod_bsp_input_vm_deinit()
// stops listener delivery at shutdown. So the task never schedules work for,
// or hands events to, a VM that's gone. If another workstream also needs
// these hooks, call both from one function.
void mod_bsp_input_vm_init(void);
void mod_bsp_input_vm_deinit(void);
#define MICROPY_PORT_INIT_FUNC   mod_bsp_input_vm_init()
#define MICROPY_PORT_DEINIT_FUNC mod_bsp_input_vm_deinit()

// ---- End of workstream C ----

// ---- Workstream A: REPL parity ----
//
// The REPL is upstream's shared/runtime/pyexec.c + shared/readline/readline.c
// (see repl/mp_repl.c), the console I/O HAL is port/mphal_console.c.

// Use our own mphalport header instead of the embed port's (nearly empty)
// one: it adds the interrupt-char API needed by pyexec.c (see
// port/mphalport_esp.h).
#undef MICROPY_MPHALPORT_H
#define MICROPY_MPHALPORT_H "mphalport_esp.h"

// Banner: "MicroPython vX on DATE; <board> with <chip>". sdkconfig.h isn't
// available during build_python.sh's host-side qstr pass (see the
// __has_include() note further below), so fall back to generic names there;
// the strings don't affect qstr generation.
#if __has_include("sdkconfig.h")
#include "sdkconfig.h"
#endif
#if defined(CONFIG_BSP_TARGET_TANMATSU)
#define MICROPY_HW_BOARD_NAME "Tanmatsu"
#elif defined(CONFIG_BSP_TARGET_MCH2022)
#define MICROPY_HW_BOARD_NAME "MCH2022"
#elif defined(CONFIG_BSP_TARGET_KAMI)
#define MICROPY_HW_BOARD_NAME "Kami"
#elif defined(CONFIG_BSP_TARGET_WHY2025)
#define MICROPY_HW_BOARD_NAME "WHY2025"
#elif defined(CONFIG_BSP_TARGET_HACKERHOTEL_2024)
#define MICROPY_HW_BOARD_NAME "Hackerhotel 2024"
#elif defined(CONFIG_BSP_TARGET_HACKADAY2025)
#define MICROPY_HW_BOARD_NAME "Hackaday 2025"
#elif defined(CONFIG_BSP_TARGET_HELTECV3)
#define MICROPY_HW_BOARD_NAME "Heltec V3"
#elif defined(CONFIG_BSP_TARGET_ESP32_P4_FUNCTION_EV_BOARD)
#define MICROPY_HW_BOARD_NAME "ESP32-P4 Function EV Board"
#elif defined(CONFIG_BSP_TARGET_ESP32_S31_KORVO_1)
#define MICROPY_HW_BOARD_NAME "ESP32-S31 Korvo 1"
#else
#define MICROPY_HW_BOARD_NAME "ESP-IDF board"
#endif
#if defined(CONFIG_IDF_TARGET_ESP32P4)
#define MICROPY_HW_MCU_NAME "ESP32-P4"
#elif defined(CONFIG_IDF_TARGET_ESP32)
#define MICROPY_HW_MCU_NAME "ESP32"
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
#define MICROPY_HW_MCU_NAME "ESP32-S3"
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
#define MICROPY_HW_MCU_NAME "ESP32-C6"
#elif defined(CONFIG_IDF_TARGET)
#define MICROPY_HW_MCU_NAME CONFIG_IDF_TARGET
#else
#define MICROPY_HW_MCU_NAME "ESP-IDF"
#endif

// Atomic sections: see workstream C's block above (shared with the console
// reader task in port/mphal_console.c, which raises KeyboardInterrupt from
// outside the MicroPython task).

// Line editing, as in the upstream esp32 port: history, emacs-style keys
// (Ctrl-A/E/K/N/P/..., Alt-B/F word moves), auto-indent and tab completion
// (MICROPY_HELPER_REPL, enabled above).
#define MICROPY_REPL_EMACS_KEYS             (1)
#define MICROPY_REPL_EMACS_WORDS_MOVE       (1)
#define MICROPY_REPL_EMACS_EXTRA_WORDS_MOVE (1)
#define MICROPY_REPL_AUTO_INDENT            (1)
#define MICROPY_READLINE_HISTORY_SIZE       (8)

// Ctrl-C raises KeyboardInterrupt (the console reader task in
// port/mphal_console.c calls mp_sched_keyboard_interrupt()).
#define MICROPY_KBD_EXCEPTION (1)

// help(), help(obj), help('modules'), input(), the micropython module
// (incl. mem_info()/stack_use()), and sys.stdin/stdout/stderr (with .buffer).
#define MICROPY_PY_BUILTINS_HELP         (1)
#define MICROPY_PY_BUILTINS_HELP_MODULES (1)
#define MICROPY_PY_BUILTINS_INPUT        (1)
#define MICROPY_PY_MICROPYTHON           (1)
#define MICROPY_PY_MICROPYTHON_MEM_INFO  (1)
#define MICROPY_PY_SYS_STDFILES          (1)
#define MICROPY_PY_SYS_STDIO_BUFFER      (1)

// Turn deep recursion into "RuntimeError: maximum recursion depth exceeded"
// instead of a FreeRTOS stack overflow panic. The margin covers what runs
// below the last check (ESP-IDF driver calls for console output, FreeRTOS,
// interrupt frames on the task stack); repl/mp_repl.c sets the limit from
// CONFIG_MICROPYTHON_TASK_STACK_SIZE.
#define MICROPY_STACK_CHECK        (1)
#define MICROPY_STACK_CHECK_MARGIN (2048)

// Port root pointers (e.g. readline's history, MP_REGISTER_ROOT_POINTER)
// live in the VM state, as on every upstream port.
#ifndef MP_STATE_PORT
#define MP_STATE_PORT MP_STATE_VM
#endif

// ---- End of workstream A ----

// ---- Workstream D: bsp display section and pax ----

// pax.Buffer pixel memory and loaded pax.Font data live outside the GC heap
// and must be freed when the VM shuts down, since a soft reset discards the
// GC heap without running finalisers (modules/modpax.c). This replaces
// workstream C's MICROPY_PORT_DEINIT_FUNC with one that does both.
void mod_pax_vm_deinit(void);
#undef MICROPY_PORT_DEINIT_FUNC
#define MICROPY_PORT_DEINIT_FUNC \
    do { \
        mod_bsp_input_vm_deinit(); \
        mod_pax_vm_deinit(); \
    } while (0)

// ---- End of workstream D ----
