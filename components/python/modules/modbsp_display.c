/*
 * "bsp" module, part 5: bindings for (part of) bsp/display.h.
 *
 * Only the backlight and the flush state functions are exposed directly:
 * the rest of display.h (panel handles, framebuffer pointers, tearing
 * effect, VCOM) either hands out raw pointers or is low-level panel
 * configuration that Python shouldn't need. Drawing goes through the `pax`
 * module (modpax.c), and bsp.display_blit() sends a pax buffer to the panel.
 *
 * The functions are added to the single `bsp` module table in modbsp.c.
 * Targets without a display return ESP_ERR_NOT_SUPPORTED, which becomes an
 * OSError.
 */

#include <stdint.h>

#include "py/obj.h"
#include "py/runtime.h"

#include "bsp/display.h"
#include "display_console.h"
#include "modbsp.h"
#include "modpax.h"
#include "pax_gfx.h"

// bsp.display_get_backlight_brightness() -> int (percent)
static mp_obj_t mod_bsp_display_get_backlight_brightness(void) {
    uint8_t percentage = 0;
    mod_bsp_check_esp_err(bsp_display_get_backlight_brightness(&percentage));
    return MP_OBJ_NEW_SMALL_INT(percentage);
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_display_get_backlight_brightness_obj, mod_bsp_display_get_backlight_brightness);

// bsp.display_set_backlight_brightness(percentage)
static mp_obj_t mod_bsp_display_set_backlight_brightness(mp_obj_t percentage_in) {
    mp_int_t percentage = mp_obj_get_int(percentage_in);
    if (percentage < 0 || percentage > 100) {
        mp_raise_ValueError(MP_ERROR_TEXT("percentage must be 0..100"));
    }
    mod_bsp_check_esp_err(bsp_display_set_backlight_brightness((uint8_t)percentage));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_display_set_backlight_brightness_obj, mod_bsp_display_set_backlight_brightness);

// bsp.display_wait(timeout_ms)
//
// Waits until the transfer started by the last display_blit() is done. A
// negative timeout waits forever (UINT32_MAX in C). Raises
// OSError(ESP_ERR_TIMEOUT) on timeout, and OSError(ESP_ERR_INVALID_STATE)
// when woken up by display_interrupt() before the transfer finished.
static mp_obj_t mod_bsp_display_wait(mp_obj_t timeout_in) {
    mp_int_t timeout = mp_obj_get_int(timeout_in);
    mod_bsp_check_esp_err(bsp_display_wait(timeout < 0 ? UINT32_MAX : (uint32_t)timeout));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_1(mod_bsp_display_wait_obj, mod_bsp_display_wait);

// bsp.display_get_busy() -> bool
static mp_obj_t mod_bsp_display_get_busy(void) {
    return mp_obj_new_bool(bsp_display_get_busy());
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_display_get_busy_obj, mod_bsp_display_get_busy);

// bsp.display_interrupt(): wakes up tasks blocked in display_wait().
static mp_obj_t mod_bsp_display_interrupt(void) {
    mod_bsp_check_esp_err(bsp_display_interrupt());
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_bsp_display_interrupt_obj, mod_bsp_display_interrupt);

// bsp.display_blit(buf=None)
//
// Sends a whole pax buffer to the display:
//   bsp_display_blit(0, 0, h_res, v_res, pax_buf_get_pixels(buf))
// With no buffer (or None) it sends the display framebuffer (main.c's fb).
//
// bsp_display_blit() reads h_res x v_res pixels in the panel's format from
// the pointer, so the buffer must match the panel exactly, or the display
// driver would read past the end of it. This checks the buffer's raw
// (unrotated) size, its pixel type (mapped from the panel's color format
// like main.c does) and its byte order, and raises ValueError on any
// mismatch. The buffer's orientation doesn't matter: it only changes how
// PAX draws into it. pax.display_buffer() creates a buffer that matches.
//
// The transfer may still be running when this returns (see display_wait());
// a pax.Buffer that is destroyed meanwhile waits for it first.
static mp_obj_t mod_bsp_display_blit(size_t n_args, mp_obj_t const *pos_args, mp_map_t *kw_args) {
    enum { ARG_buf };
    static mp_arg_t const allowed_args[] = {
        {MP_QSTR_buf, MP_ARG_OBJ, {.u_rom_obj = MP_ROM_NONE}},
    };
    mp_arg_val_t args[MP_ARRAY_SIZE(allowed_args)];
    mp_arg_parse_all(n_args, pos_args, kw_args, MP_ARRAY_SIZE(allowed_args), allowed_args, args);

    pax_buf_t *buf = mod_pax_buffer_arg(args[ARG_buf].u_obj);

    size_t                     h_res = 0, v_res = 0;
    bsp_display_color_format_t format = 0;
    bsp_display_endianness_t   endian = 0;
    mod_bsp_check_esp_err(bsp_display_get_parameters(&h_res, &v_res, &format, &endian));

    pax_buf_type_t type;
    if (!mod_pax_type_from_display_format(format, &type)) {
        mp_raise_ValueError(MP_ERROR_TEXT("display color format not supported by PAX"));
    }
    if ((size_t)pax_buf_get_width_raw(buf) != h_res || (size_t)pax_buf_get_height_raw(buf) != v_res) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("buffer is %dx%d but the display is %dx%d"),
                          pax_buf_get_width_raw(buf), pax_buf_get_height_raw(buf), (int)h_res, (int)v_res);
    }
    if (pax_buf_get_type(buf) != type) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("buffer type is %d but the display needs %d"),
                          (int)pax_buf_get_type(buf), (int)type);
    }
    // The byte order only matters for multi-byte pixels.
    bool reversed = endian == BSP_DISPLAY_ENDIAN_BIG;
    if (buf->type_info.bpp > 8 && buf->reverse_endianness != reversed) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("buffer byte order doesn't match the display (needs reversed=%s)"),
                          reversed ? "True" : "False");
    }
    void const *pixels = pax_buf_get_pixels(buf);
    if (pixels == NULL) {
        mp_raise_ValueError(MP_ERROR_TEXT("buffer has no pixel memory"));
    }
#if CONFIG_MICROPYTHON_DISPLAY_CONSOLE
    // Python takes over the display from the on-screen REPL console, which
    // stops drawing until the user types at the REPL prompt again.
    mp_display_console_blit_begin();
    esp_err_t err = bsp_display_blit(0, 0, h_res, v_res, pixels);
    mp_display_console_blit_end();
    mod_bsp_check_esp_err(err);
#else
    mod_bsp_check_esp_err(bsp_display_blit(0, 0, h_res, v_res, pixels));
#endif
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_KW(mod_bsp_display_blit_obj, 0, mod_bsp_display_blit);
