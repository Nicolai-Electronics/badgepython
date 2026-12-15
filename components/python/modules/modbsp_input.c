/*
 * "bsp" module, part 3: bindings for bsp/input.h (input events, key/action
 * state, keyboard backlight and touch).
 *
 * The functions are added to the single `bsp` module table in modbsp.c, and
 * the generated modbsp_input_consts.h provides the INPUT_* constants.
 *
 * Receiving input events
 * ----------------------
 * The BSP delivers input events through one FreeRTOS queue
 * (bsp_input_get_queue()). main/main.c no longer reads it, so this module
 * owns it: a dedicated FreeRTOS task ("bsp_input", mod_bsp_input_task) runs
 * the classic loop
 *
 *     bsp_input_get_queue(&queue);
 *     for (;;) { xQueueReceive(queue, &event, portMAX_DELAY); ... }
 *
 * and routes every event, by type, to one of two private queues:
 *
 *  - If Python has a listener for the event's type (bsp.input_add_listener())
 *    or a catch-all listener, the event goes to the listener queue, and the
 *    task schedules a ROM (non-GC) dispatcher with mp_sched_schedule(). The
 *    dispatcher runs in the MicroPython task, between bytecodes or while the
 *    REPL is idle, and calls the listeners with the event as a dict. So an
 *    event that has listeners goes ONLY to the listeners: listeners and
 *    polling never race for the same event.
 *  - Otherwise the event goes to the poll queue, read by
 *    bsp.input_get_event().
 *
 * Both private queues hold MOD_BSP_INPUT_QUEUE_LENGTH events and drop the
 * oldest event when full (counted by bsp.input_dropped_events()), so the task
 * never blocks on Python and always keeps draining the BSP queue.
 *
 * The input task never touches the MicroPython heap or any GC object: it
 * only copies raw bsp_input_event_t values between FreeRTOS queues, reads
 * the plain C bitmask mod_bsp_input_listener_mask (which event types have
 * listeners) and schedules the ROM dispatcher. The listeners themselves live
 * in a root pointer that only the MicroPython task uses.
 *
 * The task and queues are created once, at the first mp_init() (from
 * mod_bsp_input_vm_init(), via MICROPY_PORT_INIT_FUNC), and live for the
 * life of the firmware, so they survive soft resets. On each
 * mp_deinit()/mp_init() the listener mask is cleared, the listeners root
 * pointer reset and the private queues emptied, so nothing from the old VM
 * is ever used by the new one.
 *
 * Starting at VM init rather than on first use matters: nothing else drains
 * the BSP queue now, and some BSPs (e.g. MCH2022's RP2040 button handler)
 * xQueueSend() to it with portMAX_DELAY, which would stall their input
 * handling once the queue is full.
 */

#include <string.h>

#include "py/mphal.h"
#include "py/obj.h"
#include "py/objlist.h"
#include "py/runtime.h"
#include "py/unicode.h"

#include "bsp/input.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "display_console.h"
#include "modbsp.h"
#include "sdkconfig.h"

static const char *TAG = "bsp_input";

// Size of each private queue (events waiting for listeners, and events
// waiting for input_get_event()).
#define MOD_BSP_INPUT_QUEUE_LENGTH 32

// The input task only blocks on queues and calls mp_sched_schedule(), so a
// small stack is enough; 4 KiB leaves headroom for ESP_LOG on Xtensa.
#define MOD_BSP_INPUT_TASK_STACK_SIZE 4096

// One above the MicroPython task, so a busy Python loop can't delay draining
// the BSP queue (and stall BSPs that block on a full queue). The task blocks
// on xQueueReceive() almost all the time, so this costs nothing.
#define MOD_BSP_INPUT_TASK_PRIORITY (CONFIG_MICROPYTHON_TASK_PRIORITY + 1)

// Event types are 1..4 (INPUT_EVENT_TYPE_NAVIGATION..SCANCODE); bit N of the
// mask is set while type N has listeners, and this bit for catch-all
// listeners.
#define MOD_BSP_INPUT_CATCH_ALL_BIT (1u << 31)

// Listeners: a dict mapping an event type (int) or None (catch-all) to a
// list of callables, or MP_OBJ_NULL when there are none yet. Only used from
// the MicroPython task. (This port has no MP_STATE_PORT alias, so it's
// MP_STATE_VM(...).)
MP_REGISTER_ROOT_POINTER(mp_obj_t bsp_input_listeners);

// Shared between the input task and the MicroPython task. The queues and the
// task are created once and never deleted.
static TaskHandle_t      mod_bsp_input_task_handle      = NULL;
static QueueHandle_t     mod_bsp_input_listener_queue   = NULL;
static QueueHandle_t     mod_bsp_input_poll_queue       = NULL;
static volatile uint32_t mod_bsp_input_listener_mask    = 0;
static volatile bool     mod_bsp_input_dispatch_pending = false;
// Statistics only, so an occasional lost update between tasks is harmless.
static volatile uint32_t mod_bsp_input_dropped          = 0;

static mp_obj_t mod_bsp_input_dispatch(mp_obj_t arg);
static MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_input_dispatch_obj, mod_bsp_input_dispatch);

// Adds an event to a private queue, dropping the oldest event if it's full.
// Never blocks. Called from both tasks; each queue has a single reader.
static void mod_bsp_input_push(QueueHandle_t queue, const bsp_input_event_t *event) {
    if (xQueueSend(queue, event, 0) != pdTRUE) {
        bsp_input_event_t oldest;
        xQueueReceive(queue, &oldest, 0);
        mod_bsp_input_dropped++;
        xQueueSend(queue, event, 0);
    }
}

// Schedules the dispatcher, unless it is already scheduled. Safe to call
// from any task: mp_sched_schedule() is protected by
// MICROPY_BEGIN_ATOMIC_SECTION (see mpconfigport.h), and the scheduled
// function and its argument are both ROM objects, not GC objects.
static void mod_bsp_input_schedule_dispatch(void) {
    if (mod_bsp_input_listener_mask != 0 && !mod_bsp_input_dispatch_pending) {
        mod_bsp_input_dispatch_pending = true;
        if (!mp_sched_schedule(MP_OBJ_FROM_PTR(&mod_bsp_input_dispatch_obj), mp_const_none)) {
            // Scheduler queue full: try again with the next event.
            mod_bsp_input_dispatch_pending = false;
        }
    }
}

static bool mod_bsp_input_type_has_listeners(uint32_t mask, bsp_input_event_type_t type) {
    return (mask & MOD_BSP_INPUT_CATCH_ALL_BIT) || (type > 0 && type < 31 && (mask & (1u << type)));
}

// The input task: the xQueueReceive() loop that app_main() used to run.
static void mod_bsp_input_task(void *arg) {
    (void)arg;
    QueueHandle_t bsp_queue = NULL;
    // bsp_device_initialize() runs before the REPL starts, so this normally
    // succeeds at once; keep retrying in case a target sets up input late.
    while (bsp_input_get_queue(&bsp_queue) != ESP_OK || bsp_queue == NULL) {
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    for (;;) {
        bsp_input_event_t event;
        if (xQueueReceive(bsp_queue, &event, portMAX_DELAY) == pdTRUE) {
#if CONFIG_MICROPYTHON_DISPLAY_CONSOLE
            // While the REPL waits for input, keyboard events are console
            // input for the on-screen REPL (port/display_console.c).
            if (mp_display_console_input_event(&event)) {
                continue;
            }
#endif
            if (mod_bsp_input_type_has_listeners(mod_bsp_input_listener_mask, event.type)) {
                mod_bsp_input_push(mod_bsp_input_listener_queue, &event);
                mod_bsp_input_schedule_dispatch();
            } else {
                mod_bsp_input_push(mod_bsp_input_poll_queue, &event);
            }
        }
    }
}

// Creates the private queues and the input task, once.
static void mod_bsp_input_start(void) {
    if (mod_bsp_input_listener_queue == NULL) {
        mod_bsp_input_listener_queue = xQueueCreate(MOD_BSP_INPUT_QUEUE_LENGTH, sizeof(bsp_input_event_t));
    }
    if (mod_bsp_input_poll_queue == NULL) {
        mod_bsp_input_poll_queue = xQueueCreate(MOD_BSP_INPUT_QUEUE_LENGTH, sizeof(bsp_input_event_t));
    }
    if (mod_bsp_input_listener_queue == NULL || mod_bsp_input_poll_queue == NULL) {
        ESP_LOGE(TAG, "Failed to create input event queues");
        return;
    }
    if (mod_bsp_input_task_handle == NULL) {
        if (xTaskCreate(mod_bsp_input_task, "bsp_input", MOD_BSP_INPUT_TASK_STACK_SIZE, NULL,
                        MOD_BSP_INPUT_TASK_PRIORITY, &mod_bsp_input_task_handle) != pdPASS) {
            mod_bsp_input_task_handle = NULL;
            ESP_LOGE(TAG, "Failed to create input task");
        }
    }
}

// Raises OSError if the queues/task couldn't be created at VM init.
static void mod_bsp_input_check_started(void) {
    if (mod_bsp_input_task_handle == NULL) {
        mod_bsp_check_esp_err(ESP_ERR_NO_MEM);
    }
}

void mod_bsp_input_vm_init(void) {
    MP_STATE_VM(bsp_input_listeners) = MP_OBJ_NULL;
    mod_bsp_input_listener_mask      = 0;
    // mp_init() empties the scheduler queue, so a dispatch scheduled by the
    // previous VM is gone.
    mod_bsp_input_dispatch_pending = false;
    mod_bsp_input_dropped          = 0;
    mod_bsp_input_start();
    if (mod_bsp_input_listener_queue != NULL) {
        xQueueReset(mod_bsp_input_listener_queue);
    }
    if (mod_bsp_input_poll_queue != NULL) {
        xQueueReset(mod_bsp_input_poll_queue);
    }
}

void mod_bsp_input_vm_deinit(void) {
    // Stop routing events to (and scheduling) listeners of the dying VM.
    mod_bsp_input_listener_mask = 0;
}

static mp_obj_t mod_bsp_input_new_str(const char *data, size_t len) {
    #if MICROPY_PY_BUILTINS_STR_UNICODE && MICROPY_PY_BUILTINS_STR_UNICODE_CHECK
    // Don't let one malformed event raise UnicodeError: return bytes instead.
    if (!unicode_encoding_check(MP_ENCODING_UTF8, (const byte *)data, len)) {
        return mp_obj_new_bytes((const byte *)data, len);
    }
    #endif
    return mp_obj_new_str(data, len);
}

static void mod_bsp_input_store(mp_obj_t dict, qstr key, mp_obj_t value) {
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(key), value);
}

// Converts an event to its Python form: a dict with a "type" key (one of
// INPUT_EVENT_TYPE_*) and the fields for that type:
//   NAVIGATION: key (INPUT_NAVIGATION_KEY_*), state (bool), modifiers (int)
//   KEYBOARD:   ascii (1-char str, '' for none), utf8 (str), modifiers (int)
//   ACTION:     action (INPUT_ACTION_TYPE_*), state (bool)
//   SCANCODE:   scancode (int, with INPUT_SCANCODE_RELEASE_MODIFIER set on
//               release), state (bool, True on press; derived from scancode)
static mp_obj_t mod_bsp_input_event_to_obj(const bsp_input_event_t *event) {
    mp_obj_t dict = mp_obj_new_dict(4);
    mod_bsp_input_store(dict, MP_QSTR_type, MP_OBJ_NEW_SMALL_INT(event->type));
    switch (event->type) {
        case INPUT_EVENT_TYPE_NAVIGATION:
            mod_bsp_input_store(dict, MP_QSTR_key, MP_OBJ_NEW_SMALL_INT(event->args_navigation.key));
            mod_bsp_input_store(dict, MP_QSTR_state, mp_obj_new_bool(event->args_navigation.state));
            mod_bsp_input_store(dict, MP_QSTR_modifiers, mp_obj_new_int_from_uint(event->args_navigation.modifiers));
            break;
        case INPUT_EVENT_TYPE_KEYBOARD: {
            unsigned char ascii = (unsigned char)event->args_keyboard.ascii;
            char          ascii_str[1] = {(char)ascii};
            mod_bsp_input_store(dict, MP_QSTR_ascii,
                mod_bsp_input_new_str(ascii_str, (ascii != 0 && ascii < 0x80) ? 1 : 0));
            const char *utf8 = event->args_keyboard.utf8;
            mod_bsp_input_store(dict, MP_QSTR_utf8,
                mod_bsp_input_new_str(utf8, strnlen(utf8, sizeof(event->args_keyboard.utf8))));
            mod_bsp_input_store(dict, MP_QSTR_modifiers, mp_obj_new_int_from_uint(event->args_keyboard.modifiers));
            break;
        }
        case INPUT_EVENT_TYPE_ACTION:
            mod_bsp_input_store(dict, MP_QSTR_action, MP_OBJ_NEW_SMALL_INT(event->args_action.type));
            mod_bsp_input_store(dict, MP_QSTR_state, mp_obj_new_bool(event->args_action.state));
            break;
        case INPUT_EVENT_TYPE_SCANCODE:
            mod_bsp_input_store(dict, MP_QSTR_scancode, MP_OBJ_NEW_SMALL_INT(event->args_scancode.scancode));
            mod_bsp_input_store(dict, MP_QSTR_state,
                mp_obj_new_bool(!(event->args_scancode.scancode & BSP_INPUT_SCANCODE_RELEASE_MODIFIER)));
            break;
        default:
            break;
    }
    return dict;
}

// Looks up `key` in an event dict, returning `dflt` if it's missing.
static mp_obj_t mod_bsp_input_lookup(mp_map_t *map, qstr key, mp_obj_t dflt) {
    mp_map_elem_t *elem = mp_map_lookup(map, MP_OBJ_NEW_QSTR(key), MP_MAP_LOOKUP);
    return elem ? elem->value : dflt;
}

// The inverse of mod_bsp_input_event_to_obj(). Missing fields default to
// 0/False/''; for keyboard events utf8 defaults to the ascii character, and
// "state" is ignored for scancode events (set the release bit instead).
static void mod_bsp_input_obj_to_event(mp_obj_t obj, bsp_input_event_t *event) {
    if (!mp_obj_is_type(obj, &mp_type_dict)) {
        mp_raise_TypeError(MP_ERROR_TEXT("event must be a dict"));
    }
    mp_map_t *map  = mp_obj_dict_get_map(obj);
    mp_obj_t  zero = MP_OBJ_NEW_SMALL_INT(0);
    memset(event, 0, sizeof(*event));
    mp_obj_t type_in = mod_bsp_input_lookup(map, MP_QSTR_type, MP_OBJ_NULL);
    if (type_in == MP_OBJ_NULL) {
        mp_raise_ValueError(MP_ERROR_TEXT("event has no type"));
    }
    event->type = (bsp_input_event_type_t)mp_obj_get_int(type_in);
    switch (event->type) {
        case INPUT_EVENT_TYPE_NAVIGATION:
            event->args_navigation.key =
                (bsp_input_navigation_key_t)mp_obj_get_int(mod_bsp_input_lookup(map, MP_QSTR_key, zero));
            event->args_navigation.state     = mp_obj_is_true(mod_bsp_input_lookup(map, MP_QSTR_state, mp_const_false));
            event->args_navigation.modifiers = mp_obj_get_int_truncated(mod_bsp_input_lookup(map, MP_QSTR_modifiers, zero));
            break;
        case INPUT_EVENT_TYPE_KEYBOARD: {
            mp_obj_t ascii_in = mod_bsp_input_lookup(map, MP_QSTR_ascii, zero);
            if (mp_obj_is_str(ascii_in)) {
                size_t      len;
                const char *s = mp_obj_str_get_data(ascii_in, &len);
                if (len > 1 || (len == 1 && (unsigned char)s[0] >= 0x80)) {
                    mp_raise_ValueError(MP_ERROR_TEXT("ascii must be a single ASCII character"));
                }
                event->args_keyboard.ascii = len ? s[0] : '\0';
            } else {
                event->args_keyboard.ascii = (char)mp_obj_get_int(ascii_in);
            }
            mp_obj_t utf8_in = mod_bsp_input_lookup(map, MP_QSTR_utf8, MP_OBJ_NULL);
            if (utf8_in != MP_OBJ_NULL) {
                size_t      len;
                const char *s = mp_obj_str_get_data(utf8_in, &len);
                if (len >= sizeof(event->args_keyboard.utf8)) {
                    mp_raise_ValueError(MP_ERROR_TEXT("utf8 too long"));
                }
                memcpy(event->args_keyboard.utf8, s, len);
            } else {
                event->args_keyboard.utf8[0] = event->args_keyboard.ascii;
            }
            event->args_keyboard.modifiers = mp_obj_get_int_truncated(mod_bsp_input_lookup(map, MP_QSTR_modifiers, zero));
            break;
        }
        case INPUT_EVENT_TYPE_ACTION:
            event->args_action.type =
                (bsp_input_action_type_t)mp_obj_get_int(mod_bsp_input_lookup(map, MP_QSTR_action, zero));
            event->args_action.state = mp_obj_is_true(mod_bsp_input_lookup(map, MP_QSTR_state, mp_const_false));
            break;
        case INPUT_EVENT_TYPE_SCANCODE:
            event->args_scancode.scancode =
                (bsp_input_scancode_t)mp_obj_get_int(mod_bsp_input_lookup(map, MP_QSTR_scancode, zero));
            break;
        default:
            break;
    }
}

// Returns the listener list for `key` (an event type int, or None for the
// catch-all), or MP_OBJ_NULL if there is none. With `create`, creates the
// dict and list as needed.
static mp_obj_t mod_bsp_input_listener_list(mp_obj_t key, bool create) {
    if (MP_STATE_VM(bsp_input_listeners) == MP_OBJ_NULL) {
        if (!create) {
            return MP_OBJ_NULL;
        }
        MP_STATE_VM(bsp_input_listeners) = mp_obj_new_dict(0);
    }
    mp_map_t      *map  = mp_obj_dict_get_map(MP_STATE_VM(bsp_input_listeners));
    mp_map_elem_t *elem = mp_map_lookup(map, key, create ? MP_MAP_LOOKUP_ADD_IF_NOT_FOUND : MP_MAP_LOOKUP);
    if (elem == NULL) {
        return MP_OBJ_NULL;
    }
    if (elem->value == MP_OBJ_NULL) {
        elem->value = mp_obj_new_list(0, NULL);
    }
    return elem->value;
}

// Removes all listeners for `key`.
static void mod_bsp_input_clear_listeners(mp_obj_t key) {
    if (MP_STATE_VM(bsp_input_listeners) != MP_OBJ_NULL) {
        mp_map_lookup(mp_obj_dict_get_map(MP_STATE_VM(bsp_input_listeners)), key, MP_MAP_LOOKUP_REMOVE_IF_FOUND);
    }
}

// Recomputes which event types have listeners, for the input task.
static void mod_bsp_input_update_mask(void) {
    uint32_t mask = 0;
    if (MP_STATE_VM(bsp_input_listeners) != MP_OBJ_NULL) {
        mp_map_t *map = mp_obj_dict_get_map(MP_STATE_VM(bsp_input_listeners));
        for (size_t i = 0; i < map->alloc; i++) {
            if (!mp_map_slot_is_filled(map, i)) {
                continue;
            }
            size_t    len;
            mp_obj_t *items;
            mp_obj_list_get(map->table[i].value, &len, &items);
            if (len == 0) {
                continue;
            }
            mp_obj_t key = map->table[i].key;
            mask |= key == mp_const_none ? MOD_BSP_INPUT_CATCH_ALL_BIT : (1u << MP_OBJ_SMALL_INT_VALUE(key));
        }
    }
    mod_bsp_input_listener_mask = mask;
    // Events may be left in the listener queue for types that just lost their
    // listeners; make sure the dispatcher runs to move them to the poll queue.
    if (uxQueueMessagesWaiting(mod_bsp_input_listener_queue) > 0 && !mod_bsp_input_dispatch_pending) {
        mod_bsp_input_dispatch_pending = true;
        if (!mp_sched_schedule(MP_OBJ_FROM_PTR(&mod_bsp_input_dispatch_obj), mp_const_none)) {
            mod_bsp_input_dispatch_pending = false;
        }
    }
}

// Runs in the MicroPython task (from the scheduler): hands every event in
// the listener queue to the listeners for its type, then to the catch-all
// listeners, all with the same event dict.
static mp_obj_t mod_bsp_input_dispatch(mp_obj_t arg) {
    (void)arg;
    // Clear first, so an event that arrives while a listener runs schedules
    // a new dispatch.
    mod_bsp_input_dispatch_pending = false;
    bsp_input_event_t event;
    while (xQueueReceive(mod_bsp_input_listener_queue, &event, 0) == pdTRUE) {
        mp_obj_t lists[2] = {
            mod_bsp_input_listener_list(MP_OBJ_NEW_SMALL_INT(event.type), false),
            mod_bsp_input_listener_list(mp_const_none, false),
        };
        // Snapshot the listeners, so a listener can add or remove listeners
        // without disturbing this loop.
        size_t   total = 0;
        size_t   lens[2] = {0, 0};
        mp_obj_t *items[2] = {NULL, NULL};
        for (int i = 0; i < 2; i++) {
            if (lists[i] != MP_OBJ_NULL) {
                mp_obj_list_get(lists[i], &lens[i], &items[i]);
                total += lens[i];
            }
        }
        if (total == 0) {
            // Its listeners were removed after the event was routed here.
            mod_bsp_input_push(mod_bsp_input_poll_queue, &event);
            continue;
        }
        mp_obj_tuple_t *snapshot = MP_OBJ_TO_PTR(mp_obj_new_tuple(total, NULL));
        memcpy(snapshot->items, items[0], lens[0] * sizeof(mp_obj_t));
        memcpy(snapshot->items + lens[0], items[1], lens[1] * sizeof(mp_obj_t));
        mp_obj_t event_obj = mod_bsp_input_event_to_obj(&event);
        for (size_t i = 0; i < total; i++) {
            // An exception in a listener is printed and doesn't stop the
            // other listeners or the remaining events.
            mp_call_function_1_protected(snapshot->items[i], event_obj);
        }
    }
    return mp_const_none;
}

// bsp.input_get_queue() -> int
//
// Returns the BSP's event queue handle as an opaque integer, for passing to
// native code. Python can't read FreeRTOS queues, and this module's input
// task already reads it (reading it elsewhere would steal events): use
// input_get_event() or input_add_listener() instead.
static mp_obj_t mod_bsp_input_get_queue(void) {
    QueueHandle_t queue = NULL;
    mod_bsp_check_esp_err(bsp_input_get_queue(&queue));
    return mp_obj_new_int_from_uint((uintptr_t)queue);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_input_get_queue_obj, mod_bsp_input_get_queue);

// bsp.input_needs_on_screen_keyboard() -> bool
static mp_obj_t mod_bsp_input_needs_on_screen_keyboard(void) {
    return mp_obj_new_bool(bsp_input_needs_on_screen_keyboard());
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_input_needs_on_screen_keyboard_obj, mod_bsp_input_needs_on_screen_keyboard);

// bsp.input_get_backlight_brightness() -> int (percent)
static mp_obj_t mod_bsp_input_get_backlight_brightness(void) {
    uint8_t percentage = 0;
    mod_bsp_check_esp_err(bsp_input_get_backlight_brightness(&percentage));
    return MP_OBJ_NEW_SMALL_INT(percentage);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_input_get_backlight_brightness_obj, mod_bsp_input_get_backlight_brightness);

// bsp.input_set_backlight_brightness(percentage)
static mp_obj_t mod_bsp_input_set_backlight_brightness(mp_obj_t percentage_in) {
    mp_int_t percentage = mp_obj_get_int(percentage_in);
    if (percentage < 0 || percentage > 100) {
        mp_raise_ValueError(MP_ERROR_TEXT("percentage must be 0-100"));
    }
    mod_bsp_check_esp_err(bsp_input_set_backlight_brightness((uint8_t)percentage));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_input_set_backlight_brightness_obj, mod_bsp_input_set_backlight_brightness);

// bsp.input_read_navigation_key(key) -> bool
static mp_obj_t mod_bsp_input_read_navigation_key(mp_obj_t key_in) {
    bool state = false;
    mod_bsp_check_esp_err(bsp_input_read_navigation_key((bsp_input_navigation_key_t)mp_obj_get_int(key_in), &state));
    return mp_obj_new_bool(state);
}
MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_input_read_navigation_key_obj, mod_bsp_input_read_navigation_key);

// bsp.input_read_scancode(scancode) -> bool
static mp_obj_t mod_bsp_input_read_scancode(mp_obj_t scancode_in) {
    bool state = false;
    mod_bsp_check_esp_err(bsp_input_read_scancode((bsp_input_scancode_t)mp_obj_get_int(scancode_in), &state));
    return mp_obj_new_bool(state);
}
MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_input_read_scancode_obj, mod_bsp_input_read_scancode);

// bsp.input_read_action(action) -> bool
static mp_obj_t mod_bsp_input_read_action(mp_obj_t action_in) {
    bool state = false;
    mod_bsp_check_esp_err(bsp_input_read_action((bsp_input_action_type_t)mp_obj_get_int(action_in), &state));
    return mp_obj_new_bool(state);
}
MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_input_read_action_obj, mod_bsp_input_read_action);

// bsp.input_get_touch_coordinates(max_count=10) -> [(x, y, strength), ...]
static mp_obj_t mod_bsp_input_get_touch_coordinates(size_t n_args, const mp_obj_t *args) {
    mp_int_t max_count = n_args > 0 ? mp_obj_get_int(args[0]) : 10;
    if (max_count < 1 || max_count > 255) {
        mp_raise_ValueError(MP_ERROR_TEXT("max_count must be 1-255"));
    }
    uint16_t x[max_count], y[max_count], strength[max_count];
    uint8_t  count = 0;
    mod_bsp_check_esp_err(bsp_input_get_touch_coordinates(x, y, strength, &count, (uint8_t)max_count));
    if (count > max_count) {
        count = max_count;
    }
    mp_obj_t list = mp_obj_new_list(0, NULL);
    for (uint8_t i = 0; i < count; i++) {
        mp_obj_t point[3] = {MP_OBJ_NEW_SMALL_INT(x[i]), MP_OBJ_NEW_SMALL_INT(y[i]), MP_OBJ_NEW_SMALL_INT(strength[i])};
        mp_obj_list_append(list, mp_obj_new_tuple(3, point));
    }
    return list;
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_bsp_input_get_touch_coordinates_obj, 0, 1, mod_bsp_input_get_touch_coordinates);

// bsp.input_inject_event(event)
//
// `event` is a dict in the same form input_get_event() returns. The BSP
// puts it into its event queue (bypassing input hooks), so it reaches Python
// exactly like a real event: through a listener or input_get_event().
static mp_obj_t mod_bsp_input_inject_event(mp_obj_t event_in) {
    bsp_input_event_t event;
    mod_bsp_input_obj_to_event(event_in, &event);
    mod_bsp_check_esp_err(bsp_input_inject_event(&event));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_input_inject_event_obj, mod_bsp_input_inject_event);


// bsp.input_get_event(timeout_ms=0) -> dict or None
//
// Returns the next input event that has no listener (see
// mod_bsp_input_event_to_obj() for the format), or None if none arrived
// within timeout_ms. timeout_ms=0 polls, and a negative value or None waits
// forever. While waiting, scheduled callbacks (including listeners) run and
// pending exceptions such as KeyboardInterrupt are raised. Events of types
// that have a listener never show up here.
static mp_obj_t mod_bsp_input_get_event(size_t n_args, const mp_obj_t *args) {
    mp_int_t timeout_ms = 0;
    if (n_args > 0) {
        timeout_ms = args[0] == mp_const_none ? -1 : mp_obj_get_int(args[0]);
    }
    mod_bsp_input_check_started();

    bsp_input_event_t event;
    mp_uint_t         start = mp_hal_ticks_ms();
    for (;;) {
        // Wait in short slices so that callbacks and Ctrl-C keep working.
        TickType_t wait = 0;
        if (timeout_ms != 0) {
            mp_int_t remaining = 10;
            if (timeout_ms > 0) {
                remaining = timeout_ms - (mp_int_t)(mp_hal_ticks_ms() - start);
                if (remaining > 10) {
                    remaining = 10;
                }
            }
            wait = remaining > 0 ? pdMS_TO_TICKS(remaining) : 0;
            if (remaining > 0 && wait == 0) {
                wait = 1;
            }
        }
        if (xQueueReceive(mod_bsp_input_poll_queue, &event, wait) == pdTRUE) {
            return mod_bsp_input_event_to_obj(&event);
        }
        if (timeout_ms == 0 || (timeout_ms > 0 && (mp_int_t)(mp_hal_ticks_ms() - start) >= timeout_ms)) {
            return mp_const_none;
        }
        mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS);
    }
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_bsp_input_get_event_obj, 0, 1, mod_bsp_input_get_event);

// Validates an event type argument: an INPUT_EVENT_TYPE_* value
// (NAVIGATION..SCANCODE), or None for "any type". Returns the dict key.
static mp_obj_t mod_bsp_input_listener_key(mp_obj_t type_in) {
    if (type_in == mp_const_none) {
        return mp_const_none;
    }
    mp_int_t type = mp_obj_get_int(type_in);
    if (type <= INPUT_EVENT_TYPE_NONE || type >= INPUT_EVENT_TYPE_LAST) {
        mp_raise_ValueError(MP_ERROR_TEXT("invalid event type"));
    }
    return MP_OBJ_NEW_SMALL_INT(type);
}

// bsp.input_add_listener(event_type, fn)
//
// Calls fn(event) for every event of event_type (an INPUT_EVENT_TYPE_*
// constant), or of any type if event_type is None. Listeners run in the
// MicroPython task through the scheduler: while Python code runs, sleeps or
// waits, and while the REPL is idle. Type listeners run before catch-all
// listeners, each in the order added, and all get the same event dict. Adding
// the same function twice calls it twice. Events of a type with listeners go
// only to the listeners, not to input_get_event(). A soft reset removes all
// listeners.
static mp_obj_t mod_bsp_input_add_listener(mp_obj_t type_in, mp_obj_t fn_in) {
    mp_obj_t key = mod_bsp_input_listener_key(type_in);
    if (!mp_obj_is_callable(fn_in)) {
        mp_raise_TypeError(MP_ERROR_TEXT("listener must be callable"));
    }
    mod_bsp_input_check_started();
    mp_obj_list_append(mod_bsp_input_listener_list(key, true), fn_in);
    mod_bsp_input_update_mask();
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_2(mod_bsp_input_add_listener_obj, mod_bsp_input_add_listener);

// bsp.input_remove_listener(event_type, fn=None)
//
// Removes one registration of fn for event_type (None: the catch-all), or
// all listeners for event_type if fn is omitted or None. Raises ValueError
// if fn isn't registered for that type.
static mp_obj_t mod_bsp_input_remove_listener(size_t n_args, const mp_obj_t *args) {
    mp_obj_t key  = mod_bsp_input_listener_key(args[0]);
    mp_obj_t fn   = n_args > 1 ? args[1] : mp_const_none;
    mp_obj_t list = mod_bsp_input_listener_list(key, false);
    if (fn == mp_const_none) {
        mod_bsp_input_clear_listeners(key);
    } else {
        size_t    len   = 0;
        mp_obj_t *items = NULL;
        if (list != MP_OBJ_NULL) {
            mp_obj_list_get(list, &len, &items);
        }
        size_t i = 0;
        while (i < len && !mp_obj_equal(items[i], fn)) {
            i++;
        }
        if (i == len) {
            mp_raise_ValueError(MP_ERROR_TEXT("listener not registered"));
        }
        mp_obj_list_remove(list, items[i]);
    }
    mod_bsp_input_update_mask();
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_bsp_input_remove_listener_obj, 1, 2, mod_bsp_input_remove_listener);

// bsp.input_set_callback(fn)
//
// Kept for compatibility: makes fn the only catch-all listener (that is,
// input_remove_listener(None) then input_add_listener(None, fn)). None
// removes the catch-all listeners.
static mp_obj_t mod_bsp_input_set_callback(mp_obj_t fn_in) {
    if (fn_in != mp_const_none && !mp_obj_is_callable(fn_in)) {
        mp_raise_TypeError(MP_ERROR_TEXT("callback must be callable or None"));
    }
    mod_bsp_input_check_started();
    mod_bsp_input_clear_listeners(mp_const_none);
    if (fn_in != mp_const_none) {
        mp_obj_list_append(mod_bsp_input_listener_list(mp_const_none, true), fn_in);
    }
    mod_bsp_input_update_mask();
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_input_set_callback_obj, mod_bsp_input_set_callback);

// bsp.input_clear_events()
//
// Discards the events waiting for input_get_event().
static mp_obj_t mod_bsp_input_clear_events(void) {
    mod_bsp_input_check_started();
    xQueueReset(mod_bsp_input_poll_queue);
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_input_clear_events_obj, mod_bsp_input_clear_events);

// bsp.input_dropped_events() -> int
//
// Returns how many events were dropped (oldest first) because a private
// queue was full, since the last call or soft reset, then resets the count.
static mp_obj_t mod_bsp_input_dropped_events(void) {
    uint32_t dropped = mod_bsp_input_dropped;
    mod_bsp_input_dropped -= dropped;
    return mp_obj_new_int_from_uint(dropped);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_input_dropped_events_obj, mod_bsp_input_dropped_events);
