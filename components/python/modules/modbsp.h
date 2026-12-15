/*
 * Internal header shared by the source files that make up the "bsp"
 * MicroPython module: modbsp.c (LEDs plus the module table itself),
 * modbsp_power.c, modbsp_input.c, modbsp_orientation.c, modbsp_display.c and
 * modbsp_device.c.
 *
 * There is still a single `bsp` module (`import bsp`). The other files only
 * define function objects, and modbsp.c lists them in its globals table.
 */

#pragma once

#include "py/obj.h"
#include "esp_err.h"

// Raises an OSError if `err` indicates failure, annotated with the ESP-IDF
// error name to make debugging from the REPL easier.
void mod_bsp_check_esp_err(esp_err_t err);

// bsp/power.h (modbsp_power.c)
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_power_get_battery_information_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_power_get_battery_voltage_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_power_get_system_voltage_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_power_get_input_voltage_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_power_get_charging_configuration_obj);
MP_DECLARE_CONST_FUN_OBJ_2(mod_bsp_power_configure_charging_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_power_get_usb_host_boost_enabled_obj);
MP_DECLARE_CONST_FUN_OBJ_1(mod_bsp_power_set_usb_host_boost_enabled_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_power_get_radio_state_obj);
MP_DECLARE_CONST_FUN_OBJ_1(mod_bsp_power_set_radio_state_obj);
MP_DECLARE_CONST_FUN_OBJ_VAR_BETWEEN(mod_bsp_power_off_obj);

// bsp/input.h (modbsp_input.c)
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_input_get_queue_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_input_needs_on_screen_keyboard_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_input_get_backlight_brightness_obj);
MP_DECLARE_CONST_FUN_OBJ_1(mod_bsp_input_set_backlight_brightness_obj);
MP_DECLARE_CONST_FUN_OBJ_1(mod_bsp_input_read_navigation_key_obj);
MP_DECLARE_CONST_FUN_OBJ_1(mod_bsp_input_read_scancode_obj);
MP_DECLARE_CONST_FUN_OBJ_1(mod_bsp_input_read_action_obj);
MP_DECLARE_CONST_FUN_OBJ_VAR_BETWEEN(mod_bsp_input_get_touch_coordinates_obj);
MP_DECLARE_CONST_FUN_OBJ_1(mod_bsp_input_inject_event_obj);
MP_DECLARE_CONST_FUN_OBJ_VAR_BETWEEN(mod_bsp_input_get_event_obj);
MP_DECLARE_CONST_FUN_OBJ_1(mod_bsp_input_set_callback_obj);
MP_DECLARE_CONST_FUN_OBJ_2(mod_bsp_input_add_listener_obj);
MP_DECLARE_CONST_FUN_OBJ_VAR_BETWEEN(mod_bsp_input_remove_listener_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_input_clear_events_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_input_dropped_events_obj);

// bsp/orientation.h (modbsp_orientation.c)
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_orientation_enable_gyroscope_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_orientation_disable_gyroscope_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_orientation_enable_accelerometer_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_orientation_disable_accelerometer_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_orientation_get_obj);

// bsp/display.h (modbsp_display.c)
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_display_get_backlight_brightness_obj);
MP_DECLARE_CONST_FUN_OBJ_1(mod_bsp_display_set_backlight_brightness_obj);
MP_DECLARE_CONST_FUN_OBJ_1(mod_bsp_display_wait_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_display_get_busy_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_display_interrupt_obj);
MP_DECLARE_CONST_FUN_OBJ_KW(mod_bsp_display_blit_obj);

// bsp/device.h (modbsp_device.c)
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_device_get_name_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_device_get_manufacturer_obj);
MP_DECLARE_CONST_FUN_OBJ_0(mod_bsp_device_restart_to_launcher_obj);
