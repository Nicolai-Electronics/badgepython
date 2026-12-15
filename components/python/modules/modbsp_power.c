/*
 * "bsp" module, part 2: bindings for bsp/power.h (battery, charger, USB host
 * boost, radio power and power off).
 *
 * The functions are added to the single `bsp` module table in modbsp.c.
 * Targets that lack a feature return ESP_ERR_NOT_SUPPORTED from the BSP,
 * which turns into an OSError here, like every other BSP error.
 */

#include <string.h>

#include "py/obj.h"
#include "py/runtime.h"

#include "bsp/power.h"
#include "modbsp.h"

// bsp.power_get_battery_information() -> dict
//
// The keys match the fields of bsp_power_battery_information_t. Currents are
// in mA, voltages in mV and remaining_percentage is a float.
static mp_obj_t mod_bsp_power_get_battery_information(void) {
    bsp_power_battery_information_t info = {0};
    mod_bsp_check_esp_err(bsp_power_get_battery_information(&info));

    mp_obj_t dict = mp_obj_new_dict(10);
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_type),
        info.type ? mp_obj_new_str(info.type, strlen(info.type)) : mp_const_none);
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_power_supply_available),
        mp_obj_new_bool(info.power_supply_available));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_battery_available), mp_obj_new_bool(info.battery_available));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_charging_disabled), mp_obj_new_bool(info.charging_disabled));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_battery_charging), mp_obj_new_bool(info.battery_charging));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_maximum_charging_current),
        MP_OBJ_NEW_SMALL_INT(info.maximum_charging_current));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_current_charging_current),
        MP_OBJ_NEW_SMALL_INT(info.current_charging_current));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_voltage), MP_OBJ_NEW_SMALL_INT(info.voltage));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_charging_target_voltage),
        MP_OBJ_NEW_SMALL_INT(info.charging_target_voltage));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_remaining_percentage),
        mp_obj_new_float((mp_float_t)info.remaining_percentage));
    return dict;
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_power_get_battery_information_obj, mod_bsp_power_get_battery_information);

// The three voltage getters all have the same shape: an output parameter in
// millivolts.
static mp_obj_t mod_bsp_power_get_millivolt(esp_err_t (*getter)(uint16_t *)) {
    uint16_t millivolt = 0;
    mod_bsp_check_esp_err(getter(&millivolt));
    return MP_OBJ_NEW_SMALL_INT(millivolt);
}

// bsp.power_get_battery_voltage() -> int (mV)
static mp_obj_t mod_bsp_power_get_battery_voltage(void) {
    return mod_bsp_power_get_millivolt(bsp_power_get_battery_voltage);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_power_get_battery_voltage_obj, mod_bsp_power_get_battery_voltage);

// bsp.power_get_system_voltage() -> int (mV)
static mp_obj_t mod_bsp_power_get_system_voltage(void) {
    return mod_bsp_power_get_millivolt(bsp_power_get_system_voltage);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_power_get_system_voltage_obj, mod_bsp_power_get_system_voltage);

// bsp.power_get_input_voltage() -> int (mV)
static mp_obj_t mod_bsp_power_get_input_voltage(void) {
    return mod_bsp_power_get_millivolt(bsp_power_get_input_voltage);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_power_get_input_voltage_obj, mod_bsp_power_get_input_voltage);

// bsp.power_get_charging_configuration() -> (disabled: bool, current_ma: int)
static mp_obj_t mod_bsp_power_get_charging_configuration(void) {
    bool     disabled = false;
    uint16_t current  = 0;
    mod_bsp_check_esp_err(bsp_power_get_charging_configuration(&disabled, &current));
    mp_obj_t items[2] = {mp_obj_new_bool(disabled), MP_OBJ_NEW_SMALL_INT(current)};
    return mp_obj_new_tuple(2, items);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_power_get_charging_configuration_obj, mod_bsp_power_get_charging_configuration);

// bsp.power_configure_charging(disable, current_ma)
static mp_obj_t mod_bsp_power_configure_charging(mp_obj_t disable_in, mp_obj_t current_in) {
    mod_bsp_check_esp_err(
        bsp_power_configure_charging(mp_obj_is_true(disable_in), (uint16_t)mp_obj_get_int(current_in)));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_2(mod_bsp_power_configure_charging_obj, mod_bsp_power_configure_charging);

// bsp.power_get_usb_host_boost_enabled() -> bool
static mp_obj_t mod_bsp_power_get_usb_host_boost_enabled(void) {
    bool enabled = false;
    mod_bsp_check_esp_err(bsp_power_get_usb_host_boost_enabled(&enabled));
    return mp_obj_new_bool(enabled);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_power_get_usb_host_boost_enabled_obj, mod_bsp_power_get_usb_host_boost_enabled);

// bsp.power_set_usb_host_boost_enabled(enable)
static mp_obj_t mod_bsp_power_set_usb_host_boost_enabled(mp_obj_t enable_in) {
    mod_bsp_check_esp_err(bsp_power_set_usb_host_boost_enabled(mp_obj_is_true(enable_in)));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_power_set_usb_host_boost_enabled_obj, mod_bsp_power_set_usb_host_boost_enabled);

// bsp.power_get_radio_state() -> int (one of POWER_RADIO_STATE_*)
static mp_obj_t mod_bsp_power_get_radio_state(void) {
    bsp_radio_state_t state = BSP_POWER_RADIO_STATE_OFF;
    mod_bsp_check_esp_err(bsp_power_get_radio_state(&state));
    return MP_OBJ_NEW_SMALL_INT(state);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_power_get_radio_state_obj, mod_bsp_power_get_radio_state);

// bsp.power_set_radio_state(state)
//
// Note that on Tanmatsu the radio (ESP32-C6) provides WiFi/BLE via
// esp-hosted: switching it off or into its bootloader takes WiFi down until
// it is back in POWER_RADIO_STATE_APPLICATION (and the link is re-made).
static mp_obj_t mod_bsp_power_set_radio_state(mp_obj_t state_in) {
    mp_int_t state = mp_obj_get_int(state_in);
    // The BSP maps unknown values to "off", which is an easy way to lose WiFi
    // by accident, so reject them instead.
    if (state != BSP_POWER_RADIO_STATE_OFF && state != BSP_POWER_RADIO_STATE_BOOTLOADER &&
        state != BSP_POWER_RADIO_STATE_APPLICATION) {
        mp_raise_ValueError(MP_ERROR_TEXT("invalid radio state"));
    }
    mod_bsp_check_esp_err(bsp_power_set_radio_state((bsp_radio_state_t)state));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_power_set_radio_state_obj, mod_bsp_power_set_radio_state);

// bsp.power_off(enable_alarm_wakeup=False)
//
// Only returns if powering off failed (or isn't supported), in which case it
// raises OSError.
static mp_obj_t mod_bsp_power_off(size_t n_args, const mp_obj_t *args) {
    bool enable_alarm_wakeup = n_args > 0 && mp_obj_is_true(args[0]);
    mod_bsp_check_esp_err(bsp_power_off(enable_alarm_wakeup));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_bsp_power_off_obj, 0, 1, mod_bsp_power_off);
