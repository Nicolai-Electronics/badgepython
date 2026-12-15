/*
 * "radio" MicroPython module: WiFi connection management, as Python bindings
 * for the tanmatsu-wifi (wifi_remote.h) and wifi-manager (wifi_connection.h)
 * managed components. Networks are taken from the WiFi settings stored in
 * NVS (namespace "wifi", slots 0..254) by the launcher / wifi-manager.
 *
 * main/main.c already brings up the radio (wifi_remote_initialize()) and the
 * WiFi stack (wifi_connection_init_stack()) at boot; this module only
 * connects/disconnects. Once connected, the `socket` module (modsocket.c)
 * can be used to talk to the network.
 *
 * Python API (see the functions below for details):
 *   radio_available() -> bool
 *   wifi_connect_try_all() -> bool
 *   wifi_connection_connect(index, max_retries) -> None   (raises OSError)
 *   wifi_connection_disconnect() -> None                  (raises OSError)
 *   wifi_connection_await(max_delay_ms) -> bool
 *   wifi_connection_is_connected() -> bool
 *   wifi_get_ip_info() -> (ip, netmask, gw) | None
 *   WIFI_INFINITE_RETRIES, WIFI_SETTINGS_MAX
 *
 * Error convention: functions that *ask a question or wait for an outcome*
 * (radio_available, wifi_connect_try_all, wifi_connection_await,
 * wifi_connection_is_connected, wifi_get_ip_info) return False/None when
 * the answer is "no", including when the radio isn't available. Functions
 * that *perform an action* (wifi_connection_connect/disconnect) raise
 * OSError carrying the ESP-IDF error name if the action can't be performed,
 * e.g. an empty settings slot (ESP_ERR_NVS_NOT_FOUND) or no radio
 * (ESP_ERR_WIFI_NOT_INIT). The exception is wifi_connect_try_all(), which
 * also raises OSError when there is no radio at all (it can't even try),
 * but returns False when it tried every stored network and none worked.
 *
 * Connection attempts are tracked by this module itself rather than by the
 * wifi-manager's own retry counter and event bits, which give wrong answers
 * after a failed attempt (see "Connection attempt tracking" below). All
 * waits are done in short slices with mp_handle_pending() in between, so
 * they can be interrupted with Ctrl-C (KeyboardInterrupt).
 */

#include <stdbool.h>
#include <stdint.h>

#include "py/mperrno.h"
#include "py/mphal.h"
#include "py/obj.h"
#include "py/objmodule.h"
#include "py/runtime.h"

#include "esp_err.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "wifi_connection.h"
#include "wifi_remote.h"
#include "wifi_settings.h"

#include "modradio.h"
#include "radio_system_protocol_client.h"

static const char *TAG = "modradio";

// How long the Python-facing wait loops sleep between checks for
// completion and for pending exceptions (Ctrl-C).
#define RADIO_POLL_MS (10)

// Per-network limit used by wifi_connect_try_all(): the wifi-manager waits
// until a connection attempt either succeeds or gives up (which, with one
// retry, normally takes a few seconds), but an attempt that never produces
// an outcome must not stall the whole scan.
#define RADIO_TRY_ALL_ATTEMPT_TIMEOUT_MS (15000)

// Raises an OSError if `err` indicates failure, annotated with the ESP-IDF
// error name to make debugging from the REPL easier.
static void radio_check_esp_err(esp_err_t err) {
    if (err != ESP_OK) {
        mp_raise_msg_varg(&mp_type_OSError, MP_ERROR_TEXT("radio error %d (%s)"), (int)err, esp_err_to_name(err));
    }
}

// True once the WiFi stack set up by main.c (wifi_connection_init_stack())
// is usable. radio_available() alone isn't enough to safely call into the
// wifi-manager: if the stack failed to initialise (or was never
// initialised because the radio didn't respond), its internal event group
// is NULL and e.g. wifi_connection_is_connected() would assert.
// wifi_connection_init_stack() only gets to creating that event group after
// esp_wifi_init() succeeded, which esp_wifi_get_mode() lets us check.
static bool radio_stack_ready(void) {
    static bool ready = false;
    if (ready) {
        return true;
    }
    if (!wifi_remote_get_initialized() || wifi_get_netif() == NULL) {
        return false;
    }
    wifi_mode_t mode;
    ready = esp_wifi_get_mode(&mode) == ESP_OK;
    return ready;
}

static void radio_require_stack(void) {
    if (!radio_stack_ready()) {
        radio_check_esp_err(ESP_ERR_WIFI_NOT_INIT);
    }
}

// True if the station interface actually has an IP address right now.
//
// The wifi-manager's "connected" event bit is only cleared when a new
// connection attempt starts, not when the link goes down (e.g. after
// wifi_connection_disconnect() or losing the access point), so on its own
// wifi_connection_is_connected() keeps reporting True after a disconnect.
// esp_netif, on the other hand, brings the interface down and clears its
// address as soon as the station disconnects, and only marks it up with an
// address *before* posting IP_EVENT_STA_GOT_IP (which is what sets the
// wifi-manager's bit), so combining both is accurate and race-free.
static bool radio_link_up(void) {
    esp_netif_t *netif = wifi_get_netif();
    if (netif == NULL || !esp_netif_is_netif_up(netif)) {
        return false;
    }
    esp_netif_ip_info_t info;
    if (esp_netif_get_ip_info(netif, &info) != ESP_OK) {
        return false;
    }
    return info.ip.addr != 0;
}

static bool radio_is_connected(void) {
    return radio_stack_ready() && wifi_connection_is_connected() && radio_link_up();
}

/******************************************************************************/
// Connection attempt tracking.
//
// The wifi-manager's own outcome tracking can't be relied on:
//  - its retry counter (m_retry_count) is only reset when a connection
//    succeeds, not when wifi_connection_connect() starts a new attempt. After
//    one failed attempt the counter is already at its limit, so the next
//    attempt's first disconnect makes it give up straight away;
//  - wifi_connection_connect() clears its event bits before the
//    disconnect/stop events of the previous attempt have been processed, so
//    those stale events count against the new attempt;
//  - wifi_connection_await() never times out (its "else if
//    (WIFI_STARTED_BIT)" tests a constant) and its event group is private.
//
// So this module tracks attempts itself, with its own handler for the same
// WiFi/IP events. The wifi-manager is always asked to retry forever (so its
// stale counter never makes it give up); this module counts the disconnects
// of the current attempt, gives up once the caller's max_retries is reached,
// and then stops the station. Only events after the attempt's own
// WIFI_EVENT_STA_START are counted: the default event loop delivers events
// in order, and the stale events of the previous attempt (from the
// esp_wifi_disconnect()/esp_wifi_stop() inside wifi_connection_connect())
// are always queued before the STA_START from its esp_wifi_start().

#define RADIO_CONNECTED_BIT BIT0
#define RADIO_FAIL_BIT      BIT1

static EventGroupHandle_t radio_events     = NULL;
static volatile bool      attempt_active   = false;  // an attempt is being tracked
static volatile bool      attempt_started  = false;  // its STA_START has been seen
static volatile uint8_t   attempt_retries  = 0;      // max_retries of the attempt
static volatile uint32_t  attempt_failures = 0;      // disconnects counted so far
static TaskHandle_t       radio_stop_task  = NULL;

// Stops the station from a task of its own when an attempt gives up: the
// event handler runs in the event loop task, which must not block on the
// WiFi driver (on Tanmatsu every WiFi call is an RPC to the ESP32-C6, whose
// replies are themselves delivered through events).
static void radio_stop_task_fn(void *arg) {
    (void)arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        wifi_connection_disconnect();
    }
}

static void radio_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (attempt_active) {
            attempt_started = true;
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(radio_events, RADIO_CONNECTED_BIT);
        if (attempt_active && attempt_started) {
            // Same rule as the wifi-manager: retry while fewer than
            // max_retries disconnects have happened.
            if (attempt_retries != WIFI_INFINITE_RETRIES && attempt_failures >= attempt_retries) {
                attempt_active = false;
                xEventGroupSetBits(radio_events, RADIO_FAIL_BIT);
                xTaskNotifyGive(radio_stop_task);
            } else {
                attempt_failures++;
            }
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        if (attempt_active) {
            attempt_failures = 0;
            xEventGroupClearBits(radio_events, RADIO_FAIL_BIT);
            xEventGroupSetBits(radio_events, RADIO_CONNECTED_BIT);
        }
    }
}

// Sets up the event group, the stop task and the event handlers, once.
static void radio_tracking_init(void) {
    if (radio_events != NULL) {
        return;
    }
    radio_events = xEventGroupCreate();
    if (radio_events == NULL ||
        xTaskCreate(radio_stop_task_fn, "radio_stop", 3072, NULL, uxTaskPriorityGet(NULL), &radio_stop_task) != pdPASS) {
        mp_raise_OSError(MP_ENOMEM);
    }
    radio_check_esp_err(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_START, radio_event_handler, NULL));
    radio_check_esp_err(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, radio_event_handler, NULL));
    radio_check_esp_err(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, radio_event_handler, NULL));
}

// Starts a tracked connection attempt to settings slot `index`.
static esp_err_t radio_connect(int index, uint8_t max_retries) {
    radio_tracking_init();
    // Reset the tracking before starting the attempt, so its STA_START can't
    // be missed; stale events of an earlier attempt arrive before that.
    attempt_active   = false;
    attempt_started  = false;
    attempt_failures = 0;
    attempt_retries  = max_retries;
    xEventGroupClearBits(radio_events, RADIO_CONNECTED_BIT | RADIO_FAIL_BIT);
    attempt_active = true;
    esp_err_t err  = wifi_connection_connect((uint16_t)index, WIFI_INFINITE_RETRIES);
    if (err != ESP_OK) {
        attempt_active = false;
    }
    return err;
}

static void radio_disconnect(void) {
    attempt_active = false;
    if (radio_events != NULL) {
        xEventGroupClearBits(radio_events, RADIO_CONNECTED_BIT);
    }
    wifi_connection_disconnect();
}

// Waits up to `timeout_ms` (0 = forever) for the current connection attempt
// to succeed (true) or give up (false). Returns false straight away when no
// attempt is in progress. May raise (e.g. KeyboardInterrupt); the attempt
// itself keeps running in that case.
static bool radio_await(uint32_t timeout_ms) {
    if (!radio_stack_ready()) {
        return false;
    }
    if (!attempt_active && radio_is_connected()) {
        return true;
    }
    if (radio_events == NULL) {
        return false;
    }
    mp_uint_t start = mp_hal_ticks_ms();
    for (;;) {
        EventBits_t bits = xEventGroupGetBits(radio_events);
        if ((bits & RADIO_CONNECTED_BIT) && radio_link_up()) {
            return true;
        }
        if ((bits & RADIO_FAIL_BIT) || !attempt_active) {
            return false;
        }
        if (timeout_ms != 0 && mp_hal_ticks_ms() - start >= timeout_ms) {
            return false;
        }
        mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS);
        vTaskDelay(pdMS_TO_TICKS(RADIO_POLL_MS) ? pdMS_TO_TICKS(RADIO_POLL_MS) : 1);
    }
}

/******************************************************************************/
// Python bindings

// radio.radio_available() -> bool
//
// Whether the radio (on Tanmatsu: the ESP32-C6 co-processor, reached over
// esp-hosted) was initialised at boot. Note that on Tanmatsu this reports
// that esp-hosted was started, not that the co-processor answered.
static mp_obj_t mod_radio_radio_available(void) {
    return mp_obj_new_bool(wifi_remote_get_initialized());
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_radio_radio_available_obj, mod_radio_radio_available);

// radio.wifi_connect_try_all() -> bool
//
// Tries every network stored in NVS, in slot order, up to three rounds (like
// the C wifi_connect_try_all()), returning True as soon as one connects and
// False if none did. Raises OSError if there is no usable radio.
//
// This re-implements the C function's loop rather than calling it, so it
// can be interrupted with Ctrl-C between and during attempts (the C version
// blocks in wifi_connection_await() for as long as an attempt takes). On
// interruption the attempt in progress is stopped
// (wifi_connection_disconnect()) before the exception propagates.
static mp_obj_t mod_radio_wifi_connect_try_all(void) {
    radio_require_stack();

    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        for (int round = 0; round < 3; round++) {
            for (int index = 0; index < WIFI_SETTINGS_MAX; index++) {
                // Fails quickly (without touching the radio) for empty slots.
                if (radio_connect(index, 1) == ESP_OK) {
                    ESP_LOGI(TAG, "Connecting to network in slot %d", index);
                    if (radio_await(RADIO_TRY_ALL_ATTEMPT_TIMEOUT_MS)) {
                        nlr_pop();
                        return mp_const_true;
                    }
                }
                mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS);
            }
        }
        nlr_pop();
    } else {
        // Interrupted (or another exception): don't leave a half-finished
        // connection attempt running in the background.
        radio_disconnect();
        nlr_jump(nlr.ret_val);
    }

    ESP_LOGE(TAG, "Tried all stored networks, unable to connect");
    // Stop the last (failed) attempt from retrying in the background.
    radio_disconnect();
    return mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_radio_wifi_connect_try_all_obj, mod_radio_wifi_connect_try_all);

// radio.wifi_connection_connect(index, max_retries) -> None
//
// Starts connecting to the network stored in NVS settings slot `index`
// (0..WIFI_SETTINGS_MAX-1), retrying up to `max_retries` times after a
// disconnect (WIFI_INFINITE_RETRIES = 255 means retry forever). Returns as
// soon as the attempt has started; use wifi_connection_await() to wait for
// the outcome. Raises OSError, e.g. ESP_ERR_NVS_NOT_FOUND for an empty slot.
static mp_obj_t mod_radio_wifi_connection_connect(mp_obj_t index_in, mp_obj_t max_retries_in) {
    mp_int_t index       = mp_obj_get_int(index_in);
    mp_int_t max_retries = mp_obj_get_int(max_retries_in);
    // wifi_settings_get() takes a uint8_t slot number, so larger values
    // would silently wrap around to a different slot.
    if (index < 0 || index >= WIFI_SETTINGS_MAX) {
        mp_raise_ValueError(MP_ERROR_TEXT("index out of range"));
    }
    if (max_retries < 0 || max_retries > 255) {
        mp_raise_ValueError(MP_ERROR_TEXT("max_retries out of range"));
    }
    radio_require_stack();
    radio_check_esp_err(radio_connect((int)index, (uint8_t)max_retries));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_radio_wifi_connection_connect_obj, mod_radio_wifi_connection_connect);

// radio.wifi_connection_disconnect() -> None
//
// Disconnects and stops the WiFi station (also cancels a connection attempt
// in progress). Raises OSError if there is no usable radio.
static mp_obj_t mod_radio_wifi_connection_disconnect(void) {
    radio_require_stack();
    radio_disconnect();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_radio_wifi_connection_disconnect_obj, mod_radio_wifi_connection_disconnect);

// radio.wifi_connection_await(max_delay_ms) -> bool
//
// Waits for the connection attempt started by wifi_connection_connect() to
// succeed (True) or give up (False), for at most `max_delay_ms`
// milliseconds (0 = no limit), returning False on timeout. Interruptible
// with Ctrl-C. Returns False without waiting if there is no usable radio.
static mp_obj_t mod_radio_wifi_connection_await(mp_obj_t max_delay_ms_in) {
    mp_int_t max_delay_ms = mp_obj_get_int(max_delay_ms_in);
    if (max_delay_ms < 0) {
        mp_raise_ValueError(MP_ERROR_TEXT("max_delay_ms must be >= 0"));
    }
    return mp_obj_new_bool(radio_await((uint32_t)max_delay_ms));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_radio_wifi_connection_await_obj, mod_radio_wifi_connection_await);

// radio.wifi_connection_is_connected() -> bool
//
// True if connected to an access point and holding an IP address.
static mp_obj_t mod_radio_wifi_connection_is_connected(void) {
    return mp_obj_new_bool(radio_is_connected());
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_radio_wifi_connection_is_connected_obj, mod_radio_wifi_connection_is_connected);

// radio.wifi_get_ip_info() -> (ip, netmask, gw) or None
//
// The station's IPv4 address, netmask and gateway as dotted-quad strings,
// or None when not connected.
static mp_obj_t mod_radio_wifi_get_ip_info(void) {
    if (!radio_is_connected()) {
        return mp_const_none;
    }
    esp_netif_ip_info_t *info = wifi_get_ip_info();
    if (info == NULL) {
        return mp_const_none;
    }
    char buf[16];
    mp_obj_t items[3];
    esp_ip4addr_ntoa(&info->ip, buf, sizeof(buf));
    items[0] = mp_obj_new_str_from_cstr(buf);
    esp_ip4addr_ntoa(&info->netmask, buf, sizeof(buf));
    items[1] = mp_obj_new_str_from_cstr(buf);
    esp_ip4addr_ntoa(&info->gw, buf, sizeof(buf));
    items[2] = mp_obj_new_str_from_cstr(buf);
    return mp_obj_new_tuple(3, items);
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_radio_wifi_get_ip_info_obj, mod_radio_wifi_get_ip_info);

static const mp_rom_map_elem_t mp_module_radio_globals_table[] = {
    {MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_radio)},
    {MP_ROM_QSTR(MP_QSTR_radio_available), MP_ROM_PTR(&mod_radio_radio_available_obj)},
    {MP_ROM_QSTR(MP_QSTR_wifi_connect_try_all), MP_ROM_PTR(&mod_radio_wifi_connect_try_all_obj)},
    {MP_ROM_QSTR(MP_QSTR_wifi_connection_connect), MP_ROM_PTR(&mod_radio_wifi_connection_connect_obj)},
    {MP_ROM_QSTR(MP_QSTR_wifi_connection_disconnect), MP_ROM_PTR(&mod_radio_wifi_connection_disconnect_obj)},
    {MP_ROM_QSTR(MP_QSTR_wifi_connection_await), MP_ROM_PTR(&mod_radio_wifi_connection_await_obj)},
    {MP_ROM_QSTR(MP_QSTR_wifi_connection_is_connected), MP_ROM_PTR(&mod_radio_wifi_connection_is_connected_obj)},
    {MP_ROM_QSTR(MP_QSTR_wifi_get_ip_info), MP_ROM_PTR(&mod_radio_wifi_get_ip_info_obj)},

    // The radio co-processor's system and IR services (modradio_protocol.c)
    {MP_ROM_QSTR(MP_QSTR_system_get_information), MP_ROM_PTR(&mod_radio_system_get_information_obj)},
    {MP_ROM_QSTR(MP_QSTR_system_set_configuration), MP_ROM_PTR(&mod_radio_system_set_configuration_obj)},
    {MP_ROM_QSTR(MP_QSTR_system_nvs_list), MP_ROM_PTR(&mod_radio_system_nvs_list_obj)},
    {MP_ROM_QSTR(MP_QSTR_system_nvs_read), MP_ROM_PTR(&mod_radio_system_nvs_read_obj)},
    {MP_ROM_QSTR(MP_QSTR_system_nvs_write), MP_ROM_PTR(&mod_radio_system_nvs_write_obj)},
    {MP_ROM_QSTR(MP_QSTR_system_nvs_delete), MP_ROM_PTR(&mod_radio_system_nvs_delete_obj)},
    {MP_ROM_QSTR(MP_QSTR_ir_get_supported), MP_ROM_PTR(&mod_radio_ir_get_supported_obj)},
    {MP_ROM_QSTR(MP_QSTR_ir_set_config), MP_ROM_PTR(&mod_radio_ir_set_config_obj)},
    {MP_ROM_QSTR(MP_QSTR_ir_send_nec), MP_ROM_PTR(&mod_radio_ir_send_nec_obj)},
    {MP_ROM_QSTR(MP_QSTR_SYSTEM_NVS_TYPE_UINT8), MP_ROM_INT(RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT8)},
    {MP_ROM_QSTR(MP_QSTR_SYSTEM_NVS_TYPE_INT8), MP_ROM_INT(RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT8)},
    {MP_ROM_QSTR(MP_QSTR_SYSTEM_NVS_TYPE_UINT16), MP_ROM_INT(RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT16)},
    {MP_ROM_QSTR(MP_QSTR_SYSTEM_NVS_TYPE_INT16), MP_ROM_INT(RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT16)},
    {MP_ROM_QSTR(MP_QSTR_SYSTEM_NVS_TYPE_UINT32), MP_ROM_INT(RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT32)},
    {MP_ROM_QSTR(MP_QSTR_SYSTEM_NVS_TYPE_INT32), MP_ROM_INT(RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT32)},
    {MP_ROM_QSTR(MP_QSTR_SYSTEM_NVS_TYPE_UINT64), MP_ROM_INT(RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT64)},
    {MP_ROM_QSTR(MP_QSTR_SYSTEM_NVS_TYPE_INT64), MP_ROM_INT(RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT64)},
    {MP_ROM_QSTR(MP_QSTR_SYSTEM_NVS_TYPE_STRING), MP_ROM_INT(RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_STRING)},
    {MP_ROM_QSTR(MP_QSTR_SYSTEM_NVS_TYPE_BLOB), MP_ROM_INT(RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_BLOB)},
    {MP_ROM_QSTR(MP_QSTR_SYSTEM_NVS_TYPE_ANY), MP_ROM_INT(RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_ANY)},

    {MP_ROM_QSTR(MP_QSTR_WIFI_INFINITE_RETRIES), MP_ROM_INT(WIFI_INFINITE_RETRIES)},
    {MP_ROM_QSTR(MP_QSTR_WIFI_SETTINGS_MAX), MP_ROM_INT(WIFI_SETTINGS_MAX)},
};
static MP_DEFINE_CONST_DICT(mp_module_radio_globals, mp_module_radio_globals_table);

const mp_obj_module_t mp_module_radio = {
    .base    = {&mp_type_module},
    .globals = (mp_obj_dict_t *)&mp_module_radio_globals,
};

MP_REGISTER_MODULE(MP_QSTR_radio, mp_module_radio);
