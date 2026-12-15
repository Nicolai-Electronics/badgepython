/*
 * "bsp" module, part 6: bindings for bsp/device.h (device name and
 * manufacturer, restarting to the launcher).
 *
 * bsp_device_initialize() and bsp_device_get_initialized_without_coprocessor()
 * are deliberately not bound: device initialisation is the firmware's job
 * (main/main.c does it at boot, and calling it again would re-create the
 * I2C bus and re-initialise the display while Python may be drawing into
 * its framebuffer), and its outcome isn't something Python code handles.
 *
 * The functions are added to the single `bsp` module table in modbsp.c.
 */

#include "py/obj.h"
#include "py/runtime.h"

#include "bsp/device.h"
#include "modbsp.h"

// Long enough for any name a BSP target reports (the C API takes the buffer
// length as a uint8_t, so names can't be longer than 254 characters).
#define MOD_BSP_DEVICE_NAME_LENGTH (64)

// bsp.device_get_name() -> str
static mp_obj_t mod_bsp_device_get_name(void) {
    char name[MOD_BSP_DEVICE_NAME_LENGTH] = {0};
    mod_bsp_check_esp_err(bsp_device_get_name(name, sizeof(name)));
    return mp_obj_new_str_from_cstr(name);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_device_get_name_obj, mod_bsp_device_get_name);

// bsp.device_get_manufacturer() -> str
static mp_obj_t mod_bsp_device_get_manufacturer(void) {
    char name[MOD_BSP_DEVICE_NAME_LENGTH] = {0};
    mod_bsp_check_esp_err(bsp_device_get_manufacturer(name, sizeof(name)));
    return mp_obj_new_str_from_cstr(name);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_device_get_manufacturer_obj, mod_bsp_device_get_manufacturer);

// bsp.device_restart_to_launcher()
//
// Restarts the device into the launcher. Doesn't return.
static mp_obj_t mod_bsp_device_restart_to_launcher(void) {
    bsp_device_restart_to_launcher();
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_device_restart_to_launcher_obj, mod_bsp_device_restart_to_launcher);
