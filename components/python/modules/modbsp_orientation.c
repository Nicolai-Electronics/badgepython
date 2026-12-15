/*
 * "bsp" module, part 4: bindings for bsp/orientation.h (gyroscope and
 * accelerometer).
 *
 * The functions are added to the single `bsp` module table in modbsp.c.
 * Targets without an orientation sensor return ESP_ERR_NOT_SUPPORTED, which
 * becomes an OSError.
 */

#include "py/obj.h"
#include "py/runtime.h"

#include "bsp/orientation.h"
#include "modbsp.h"

// bsp.orientation_enable_gyroscope()
static mp_obj_t mod_bsp_orientation_enable_gyroscope(void) {
    mod_bsp_check_esp_err(bsp_orientation_enable_gyroscope());
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_orientation_enable_gyroscope_obj, mod_bsp_orientation_enable_gyroscope);

// bsp.orientation_disable_gyroscope()
static mp_obj_t mod_bsp_orientation_disable_gyroscope(void) {
    mod_bsp_check_esp_err(bsp_orientation_disable_gyroscope());
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_orientation_disable_gyroscope_obj, mod_bsp_orientation_disable_gyroscope);

// bsp.orientation_enable_accelerometer()
static mp_obj_t mod_bsp_orientation_enable_accelerometer(void) {
    mod_bsp_check_esp_err(bsp_orientation_enable_accelerometer());
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_orientation_enable_accelerometer_obj, mod_bsp_orientation_enable_accelerometer);

// bsp.orientation_disable_accelerometer()
static mp_obj_t mod_bsp_orientation_disable_accelerometer(void) {
    mod_bsp_check_esp_err(bsp_orientation_disable_accelerometer());
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_orientation_disable_accelerometer_obj, mod_bsp_orientation_disable_accelerometer);

static mp_obj_t mod_bsp_orientation_vector(float x, float y, float z) {
    mp_obj_t items[3] = {mp_obj_new_float(x), mp_obj_new_float(y), mp_obj_new_float(z)};
    return mp_obj_new_tuple(3, items);
}

// bsp.orientation_get() -> (gyro_ready, accel_ready, gyro, accel)
//
// gyro is (x, y, z) in degrees per second and accel is (x, y, z) in m/s^2
// (so about 9.8 on the axis pointing up when at rest). Either one is None
// when the sensor had no new sample ready (its *_ready flag is False): the
// BSP leaves the output values untouched in that case, so there is no valid
// reading to return. A disabled sensor never becomes ready.
static mp_obj_t mod_bsp_orientation_get(void) {
    bool  gyro_ready = false, accel_ready = false;
    float gx = 0, gy = 0, gz = 0, ax = 0, ay = 0, az = 0;
    mod_bsp_check_esp_err(bsp_orientation_get(&gyro_ready, &accel_ready, &gx, &gy, &gz, &ax, &ay, &az));
    mp_obj_t items[4] = {
        mp_obj_new_bool(gyro_ready),
        mp_obj_new_bool(accel_ready),
        gyro_ready ? mod_bsp_orientation_vector(gx, gy, gz) : mp_const_none,
        accel_ready ? mod_bsp_orientation_vector(ax, ay, az) : mp_const_none,
    };
    return mp_obj_new_tuple(4, items);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_orientation_get_obj, mod_bsp_orientation_get);
