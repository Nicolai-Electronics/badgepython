/*
 * "bsp" MicroPython module: Python bindings for (a subset of) the BSP C API
 * (managed_components/badgeteam__badge-bsp). It covers:
 *  - bsp/led.h (this file),
 *  - bsp/power.h (modbsp_power.c),
 *  - bsp/input.h (modbsp_input.c, constants in modbsp_input_consts.h),
 *  - bsp/orientation.h (modbsp_orientation.c),
 *  - bsp/display.h, backlight and flush state only, plus display_blit() for
 *    pax buffers (modbsp_display.c).
 *  - bsp/device.h (modbsp_device.c).
 * Functions are named bsp.<header>_<function>, i.e. the C name without the
 * "bsp_" prefix, and constants <HEADER>_<NAME>. All of them live in the one
 * module table at the bottom of this file, so `import bsp` is the only entry
 * point.
 *
 * Registered with MP_REGISTER_MODULE() like any upstream module: qstrs and
 * module registrations in components/python sources are picked up by
 * build_python.sh (see the "qstr stub" step there), so re-run that script
 * after adding new MP_QSTR_xxx names or modules.
 */

#include "py/obj.h"
#include "py/objmodule.h"
#include "py/runtime.h"

#include "bsp/input.h"
#include "bsp/led.h"
#include "bsp/power.h"
#include "esp_err.h"
#include "modbsp.h"

void mod_bsp_check_esp_err(esp_err_t err) {
    if (err != ESP_OK) {
        mp_raise_msg_varg(&mp_type_OSError, MP_ERROR_TEXT("bsp error %d (%s)"), (int)err, esp_err_to_name(err));
    }
}

// bsp.led_write(data)
static mp_obj_t mod_bsp_led_write(mp_obj_t data_in) {
    mp_buffer_info_t bufinfo;
    mp_get_buffer_raise(data_in, &bufinfo, MP_BUFFER_READ);
    mod_bsp_check_esp_err(bsp_led_write((const uint8_t *)bufinfo.buf, (uint32_t)bufinfo.len));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_led_write_obj, mod_bsp_led_write);

// bsp.led_set_brightness(percentage)
static mp_obj_t mod_bsp_led_set_brightness(mp_obj_t percentage_in) {
    mod_bsp_check_esp_err(bsp_led_set_brightness((uint8_t)mp_obj_get_int(percentage_in)));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_led_set_brightness_obj, mod_bsp_led_set_brightness);

// bsp.led_get_brightness() -> int
static mp_obj_t mod_bsp_led_get_brightness(void) {
    uint8_t percentage = 0;
    mod_bsp_check_esp_err(bsp_led_get_brightness(&percentage));
    return MP_OBJ_NEW_SMALL_INT(percentage);
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_led_get_brightness_obj, mod_bsp_led_get_brightness);

// bsp.led_set_mode(automatic)
static mp_obj_t mod_bsp_led_set_mode(mp_obj_t automatic_in) {
    mod_bsp_check_esp_err(bsp_led_set_mode(mp_obj_is_true(automatic_in)));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_led_set_mode_obj, mod_bsp_led_set_mode);

// bsp.led_get_mode() -> bool
static mp_obj_t mod_bsp_led_get_mode(void) {
    bool automatic = false;
    mod_bsp_check_esp_err(bsp_led_get_mode(&automatic));
    return mp_obj_new_bool(automatic);
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_led_get_mode_obj, mod_bsp_led_get_mode);

// bsp.led_send()
static mp_obj_t mod_bsp_led_send(void) {
    mod_bsp_check_esp_err(bsp_led_send());
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_led_send_obj, mod_bsp_led_send);

// bsp.led_clear()
static mp_obj_t mod_bsp_led_clear(void) {
    mod_bsp_check_esp_err(bsp_led_clear());
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_led_clear_obj, mod_bsp_led_clear);

// bsp.led_set_pixel(index, color)
static mp_obj_t mod_bsp_led_set_pixel(mp_obj_t index_in, mp_obj_t color_in) {
    mod_bsp_check_esp_err(bsp_led_set_pixel((uint32_t)mp_obj_get_int(index_in), (uint32_t)mp_obj_get_int(color_in)));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_bsp_led_set_pixel_obj, mod_bsp_led_set_pixel);

// bsp.led_set_pixel_rgb(index, red, green, blue)
static mp_obj_t mod_bsp_led_set_pixel_rgb(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    mod_bsp_check_esp_err(bsp_led_set_pixel_rgb(
        (uint32_t)mp_obj_get_int(args[0]),
        (uint8_t)mp_obj_get_int(args[1]),
        (uint8_t)mp_obj_get_int(args[2]),
        (uint8_t)mp_obj_get_int(args[3])));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_bsp_led_set_pixel_rgb_obj, 4, 4, mod_bsp_led_set_pixel_rgb);

// bsp.led_set_pixel_rgbw(index, red, green, blue, white)
static mp_obj_t mod_bsp_led_set_pixel_rgbw(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    mod_bsp_check_esp_err(bsp_led_set_pixel_rgbw(
        (uint32_t)mp_obj_get_int(args[0]),
        (uint8_t)mp_obj_get_int(args[1]),
        (uint8_t)mp_obj_get_int(args[2]),
        (uint8_t)mp_obj_get_int(args[3]),
        (uint8_t)mp_obj_get_int(args[4])));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_bsp_led_set_pixel_rgbw_obj, 5, 5, mod_bsp_led_set_pixel_rgbw);

// bsp.led_set_pixel_hsv(index, hue, saturation, value)
static mp_obj_t mod_bsp_led_set_pixel_hsv(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    mod_bsp_check_esp_err(bsp_led_set_pixel_hsv(
        (uint32_t)mp_obj_get_int(args[0]),
        (uint16_t)mp_obj_get_int(args[1]),
        (uint8_t)mp_obj_get_int(args[2]),
        (uint8_t)mp_obj_get_int(args[3])));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_bsp_led_set_pixel_hsv_obj, 4, 4, mod_bsp_led_set_pixel_hsv);

// bsp.led_get_count() -> int
static mp_obj_t mod_bsp_led_get_count(void) {
    uint32_t count = 0;
    mod_bsp_check_esp_err(bsp_led_get_count(&count));
    return mp_obj_new_int_from_uint(count);
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_led_get_count_obj, mod_bsp_led_get_count);

static const mp_rom_map_elem_t mp_module_bsp_globals_table[] = {
    { MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_bsp) },
    { MP_ROM_QSTR(MP_QSTR_led_write), MP_ROM_PTR(&mod_bsp_led_write_obj) },
    { MP_ROM_QSTR(MP_QSTR_led_set_brightness), MP_ROM_PTR(&mod_bsp_led_set_brightness_obj) },
    { MP_ROM_QSTR(MP_QSTR_led_get_brightness), MP_ROM_PTR(&mod_bsp_led_get_brightness_obj) },
    { MP_ROM_QSTR(MP_QSTR_led_set_mode), MP_ROM_PTR(&mod_bsp_led_set_mode_obj) },
    { MP_ROM_QSTR(MP_QSTR_led_get_mode), MP_ROM_PTR(&mod_bsp_led_get_mode_obj) },
    { MP_ROM_QSTR(MP_QSTR_led_send), MP_ROM_PTR(&mod_bsp_led_send_obj) },
    { MP_ROM_QSTR(MP_QSTR_led_clear), MP_ROM_PTR(&mod_bsp_led_clear_obj) },
    { MP_ROM_QSTR(MP_QSTR_led_set_pixel), MP_ROM_PTR(&mod_bsp_led_set_pixel_obj) },
    { MP_ROM_QSTR(MP_QSTR_led_set_pixel_rgb), MP_ROM_PTR(&mod_bsp_led_set_pixel_rgb_obj) },
    { MP_ROM_QSTR(MP_QSTR_led_set_pixel_rgbw), MP_ROM_PTR(&mod_bsp_led_set_pixel_rgbw_obj) },
    { MP_ROM_QSTR(MP_QSTR_led_set_pixel_hsv), MP_ROM_PTR(&mod_bsp_led_set_pixel_hsv_obj) },
    { MP_ROM_QSTR(MP_QSTR_led_get_count), MP_ROM_PTR(&mod_bsp_led_get_count_obj) },

    // bsp/power.h
    { MP_ROM_QSTR(MP_QSTR_power_get_battery_information), MP_ROM_PTR(&mod_bsp_power_get_battery_information_obj) },
    { MP_ROM_QSTR(MP_QSTR_power_get_battery_voltage), MP_ROM_PTR(&mod_bsp_power_get_battery_voltage_obj) },
    { MP_ROM_QSTR(MP_QSTR_power_get_system_voltage), MP_ROM_PTR(&mod_bsp_power_get_system_voltage_obj) },
    { MP_ROM_QSTR(MP_QSTR_power_get_input_voltage), MP_ROM_PTR(&mod_bsp_power_get_input_voltage_obj) },
    { MP_ROM_QSTR(MP_QSTR_power_get_charging_configuration), MP_ROM_PTR(&mod_bsp_power_get_charging_configuration_obj) },
    { MP_ROM_QSTR(MP_QSTR_power_configure_charging), MP_ROM_PTR(&mod_bsp_power_configure_charging_obj) },
    { MP_ROM_QSTR(MP_QSTR_power_get_usb_host_boost_enabled), MP_ROM_PTR(&mod_bsp_power_get_usb_host_boost_enabled_obj) },
    { MP_ROM_QSTR(MP_QSTR_power_set_usb_host_boost_enabled), MP_ROM_PTR(&mod_bsp_power_set_usb_host_boost_enabled_obj) },
    { MP_ROM_QSTR(MP_QSTR_power_get_radio_state), MP_ROM_PTR(&mod_bsp_power_get_radio_state_obj) },
    { MP_ROM_QSTR(MP_QSTR_power_set_radio_state), MP_ROM_PTR(&mod_bsp_power_set_radio_state_obj) },
    { MP_ROM_QSTR(MP_QSTR_power_off), MP_ROM_PTR(&mod_bsp_power_off_obj) },
    { MP_ROM_QSTR(MP_QSTR_POWER_CHARGING_FAULT_NONE), MP_ROM_INT(BSP_POWER_CHARGING_FAULT_NONE) },
    { MP_ROM_QSTR(MP_QSTR_POWER_CHARGING_FAULT_TEMPERATURE), MP_ROM_INT(BSP_POWER_CHARGING_FAULT_TEMPERATURE) },
    { MP_ROM_QSTR(MP_QSTR_POWER_CHARGING_FAULT_SAFETY), MP_ROM_INT(BSP_POWER_CHARGING_FAULT_SAFETY) },
    { MP_ROM_QSTR(MP_QSTR_POWER_CHARGING_FAULT_INPUT), MP_ROM_INT(BSP_POWER_CHARGING_FAULT_INPUT) },
    { MP_ROM_QSTR(MP_QSTR_POWER_RADIO_STATE_OFF), MP_ROM_INT(BSP_POWER_RADIO_STATE_OFF) },
    { MP_ROM_QSTR(MP_QSTR_POWER_RADIO_STATE_BOOTLOADER), MP_ROM_INT(BSP_POWER_RADIO_STATE_BOOTLOADER) },
    { MP_ROM_QSTR(MP_QSTR_POWER_RADIO_STATE_APPLICATION), MP_ROM_INT(BSP_POWER_RADIO_STATE_APPLICATION) },

    // bsp/input.h
    { MP_ROM_QSTR(MP_QSTR_input_get_queue), MP_ROM_PTR(&mod_bsp_input_get_queue_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_needs_on_screen_keyboard), MP_ROM_PTR(&mod_bsp_input_needs_on_screen_keyboard_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_get_backlight_brightness), MP_ROM_PTR(&mod_bsp_input_get_backlight_brightness_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_set_backlight_brightness), MP_ROM_PTR(&mod_bsp_input_set_backlight_brightness_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_read_navigation_key), MP_ROM_PTR(&mod_bsp_input_read_navigation_key_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_read_scancode), MP_ROM_PTR(&mod_bsp_input_read_scancode_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_read_action), MP_ROM_PTR(&mod_bsp_input_read_action_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_get_touch_coordinates), MP_ROM_PTR(&mod_bsp_input_get_touch_coordinates_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_inject_event), MP_ROM_PTR(&mod_bsp_input_inject_event_obj) },
    // Python-side event delivery, fed by the bsp_input task (modbsp_input.c).
    { MP_ROM_QSTR(MP_QSTR_input_get_event), MP_ROM_PTR(&mod_bsp_input_get_event_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_set_callback), MP_ROM_PTR(&mod_bsp_input_set_callback_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_add_listener), MP_ROM_PTR(&mod_bsp_input_add_listener_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_remove_listener), MP_ROM_PTR(&mod_bsp_input_remove_listener_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_clear_events), MP_ROM_PTR(&mod_bsp_input_clear_events_obj) },
    { MP_ROM_QSTR(MP_QSTR_input_dropped_events), MP_ROM_PTR(&mod_bsp_input_dropped_events_obj) },
    #include "modbsp_input_consts.h"

    // bsp/orientation.h
    { MP_ROM_QSTR(MP_QSTR_orientation_enable_gyroscope), MP_ROM_PTR(&mod_bsp_orientation_enable_gyroscope_obj) },
    { MP_ROM_QSTR(MP_QSTR_orientation_disable_gyroscope), MP_ROM_PTR(&mod_bsp_orientation_disable_gyroscope_obj) },
    { MP_ROM_QSTR(MP_QSTR_orientation_enable_accelerometer), MP_ROM_PTR(&mod_bsp_orientation_enable_accelerometer_obj) },
    { MP_ROM_QSTR(MP_QSTR_orientation_disable_accelerometer), MP_ROM_PTR(&mod_bsp_orientation_disable_accelerometer_obj) },
    { MP_ROM_QSTR(MP_QSTR_orientation_get), MP_ROM_PTR(&mod_bsp_orientation_get_obj) },

    // bsp/display.h
    { MP_ROM_QSTR(MP_QSTR_display_get_backlight_brightness), MP_ROM_PTR(&mod_bsp_display_get_backlight_brightness_obj) },
    { MP_ROM_QSTR(MP_QSTR_display_set_backlight_brightness), MP_ROM_PTR(&mod_bsp_display_set_backlight_brightness_obj) },
    { MP_ROM_QSTR(MP_QSTR_display_wait), MP_ROM_PTR(&mod_bsp_display_wait_obj) },
    { MP_ROM_QSTR(MP_QSTR_display_get_busy), MP_ROM_PTR(&mod_bsp_display_get_busy_obj) },
    { MP_ROM_QSTR(MP_QSTR_display_interrupt), MP_ROM_PTR(&mod_bsp_display_interrupt_obj) },
    { MP_ROM_QSTR(MP_QSTR_display_blit), MP_ROM_PTR(&mod_bsp_display_blit_obj) },

    // bsp/device.h
    { MP_ROM_QSTR(MP_QSTR_device_get_name), MP_ROM_PTR(&mod_bsp_device_get_name_obj) },
    { MP_ROM_QSTR(MP_QSTR_device_get_manufacturer), MP_ROM_PTR(&mod_bsp_device_get_manufacturer_obj) },
    { MP_ROM_QSTR(MP_QSTR_device_restart_to_launcher), MP_ROM_PTR(&mod_bsp_device_restart_to_launcher_obj) },
};
static MP_DEFINE_CONST_DICT(mp_module_bsp_globals, mp_module_bsp_globals_table);

const mp_obj_module_t mp_module_bsp = {
    .base = { &mp_type_module },
    .globals = (mp_obj_dict_t *)&mp_module_bsp_globals,
};

MP_REGISTER_MODULE(MP_QSTR_bsp, mp_module_bsp);
