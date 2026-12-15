/*
 * ESP-IDF implementations of the MicroPython timing HAL (py/mphal.h):
 * mp_hal_ticks_*() and mp_hal_delay_*(). Shared by every module in this
 * component that needs them (time, select, socket, ...).
 */

#include "py/mphal.h"
#include "py/runtime.h"

#include "esp_cpu.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

mp_uint_t mp_hal_ticks_ms(void) {
    return (mp_uint_t)(esp_timer_get_time() / 1000);
}

mp_uint_t mp_hal_ticks_us(void) {
    return (mp_uint_t)esp_timer_get_time();
}

mp_uint_t mp_hal_ticks_cpu(void) {
    return (mp_uint_t)esp_cpu_get_cycle_count();
}

// Sleeps for the given number of milliseconds, while still running pending
// scheduled callbacks and raising pending exceptions (e.g. KeyboardInterrupt).
void mp_hal_delay_ms(mp_uint_t ms) {
    uint64_t end = esp_timer_get_time() + (uint64_t)ms * 1000;
    for (;;) {
        mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS);
        int64_t remaining_us = (int64_t)(end - esp_timer_get_time());
        if (remaining_us <= 0) {
            break;
        }
        TickType_t ticks = pdMS_TO_TICKS(remaining_us / 1000);
        if (ticks == 0) {
            esp_rom_delay_us((uint32_t)remaining_us);
            break;
        }
        // Wake up at least every 10 ms to service pending events.
        vTaskDelay(ticks > pdMS_TO_TICKS(10) ? pdMS_TO_TICKS(10) : ticks);
    }
}

void mp_hal_delay_us(mp_uint_t us) {
    if (us >= 10000) {
        mp_hal_delay_ms(us / 1000);
        us %= 1000;
    }
    esp_rom_delay_us((uint32_t)us);
}
