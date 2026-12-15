/*
 * "pax" MicroPython module: Python bindings for the PAX graphics stack
 * (managed_components/robotman2412__pax-gfx, v2.2.2).
 *
 * Naming
 * ------
 * Functions keep their C names without the "pax_" prefix (pax_draw_rect ->
 * pax.draw_rect, matrix_2d_rotate -> pax.matrix_2d_rotate) and constants
 * drop the "PAX_" prefix (PAX_BUF_16_565RGB -> pax.BUF_16_565RGB,
 * PAX_O_ROT_CW -> pax.O_ROT_CW), so the PAX documentation maps 1:1.
 *
 * Target buffer
 * -------------
 * Every function whose C version takes the target `pax_buf_t *buf` as its
 * first parameter takes it optionally in Python, in one of two ways:
 *   - as an extra leading positional pax.Buffer:  pax.draw_rect(buf, c, x, y, w, h)
 *   - as the `buf=` keyword:                       pax.draw_rect(c, x, y, w, h, buf=buf)
 * Without one, the display framebuffer registered by main/main.c (see
 * mp_pax_set_default_buffer()) is used. The same functions are also methods
 * of pax.Buffer: buf.draw_rect(c, x, y, w, h). Functions whose own first
 * argument is a buffer (blit, draw_sprite, draw_image, ...) only treat the
 * first argument as the target when the second one is a buffer too:
 * pax.blit(sprite, 0, 0) draws on the display framebuffer and
 * pax.blit(dst, sprite, 0, 0) on dst.
 *
 * These functions are instances of one small callable type
 * (mod_pax_fun_type) instead of regular builtins, so that one call handler
 * implements the buffer convention, the argument count check and the error
 * check for all of them. The type binds self, which is what makes the same
 * objects work as pax.Buffer methods (they're listed in both tables, see
 * modpax_buffer_funcs.h). Most shape functions (a color followed by N
 * floats) and the shader functions are dispatched straight to the PAX C
 * function from a table entry, without any per-function wrapper code.
 *
 * Values
 * ------
 * Colors are 32-bit ARGB ints (0xAARRGGBB, pax_col_t). C structs are tuples:
 * pax_vec2f/pax_vec2i (x, y), pax_rectf/pax_recti (x, y, w, h), matrix_2d_t
 * (a0, a1, a2, b0, b1, b2), and point lists are sequences of (x, y).
 * Fonts are pax.Font objects (pax.FONT_SKY, ...), or None for the default
 * font.
 *
 * Errors
 * ------
 * PAX reports errors through pax_get_err() instead of return values. After
 * each call the binding checks it and raises MemoryError (PAX_ERR_NOMEM),
 * ValueError (PAX_ERR_PARAM, PAX_ERR_INF) or pax.PaxError (anything else).
 * PAX_ERR_BOUNDS (a pixel access outside the buffer) is not raised: in C it
 * just makes set_pixel() a no-op and get_pixel() return 0, and Python keeps
 * that behaviour. pax.get_err() still returns it.
 *
 * Memory
 * ------
 * The pixel memory of a pax.Buffer is allocated outside the MicroPython GC
 * heap (from PSRAM for anything larger than 16 KiB). It is freed by
 * deinit(), by the finaliser when the object is garbage collected, and when
 * the VM shuts down (soft reset). A destroyed buffer raises ValueError when
 * used. Buffers don't support the buffer protocol: a memoryview of the
 * pixels could outlive the pixel memory (memoryviews don't keep the Buffer
 * alive), so raw access goes through copying buf_get_pixels() and
 * buf_set_pixels() instead. Buffers of a palette type always have a palette
 * (a grey ramp by default), because PAX dereferences it unconditionally.
 *
 * Every function that reads or writes memory based on Python-supplied
 * offsets or sizes, which PAX itself doesn't check (the *_sized blits, raw
 * blits, draw_shape_triang indices, palette sizes), is validated here first,
 * so no Python call can make PAX read or write outside a buffer.
 *
 * Threads
 * -------
 * PAX is not thread-safe: only use it from the MicroPython task. main.c
 * stops drawing once it has started the REPL, so Python owns the display
 * framebuffer from then on.
 *
 * Not bound (see also the final report of workstream D)
 * ---------
 *  - pax_buf_init/pax_buf_destroy: pax.Buffer() and Buffer.deinit().
 *  - pax_buf_get_pixels/pax_buf_get_pixels_rw: replaced by the copying
 *    buf_get_pixels()/buf_set_pixels() (see Memory).
 *  - pax_buf_set_palette_rom: there's no ROM memory in Python; same as
 *    buf_set_palette().
 *  - pax_utf8_*: Python str already handles UTF-8.
 *  - pax_set_renderer_async/pax_set_render_engine_default/pax_set_renderer:
 *    the renderer is global, so switching it would also make main.c's
 *    drawing asynchronous (and main never calls pax_join()), and queued
 *    draw tasks could outlive Python buffers, textures and fonts. join() is
 *    provided and is a no-op with the default synchronous renderer.
 *  - Custom shaders (pax_shader_t with a callback): calling Python per pixel
 *    from inside the renderer would be far too slow and isn't safe (it could
 *    allocate or raise mid-draw). The built-in texture shaders are available
 *    through pax.Shader / shader_texture().
 *  - pax_shader_font_bmp*: internal shaders of the text renderer.
 *  - pax_dispatch_* (pax_renderer.h): renderer plumbing below the drawing API.
 *  - pax_fonts_index/pax_n_fonts: empty unless CONFIG_PAX_COMPILE_FONT_INDEX;
 *    pax.FONTS lists the built-in fonts instead, and get_font() searches it.
 *  - The pax_gui library (gui/): a separate widget toolkit, not part of the
 *    graphics core.
 */

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "py/gc.h"
#include "py/obj.h"
#include "py/objexcept.h"
#include "py/objtuple.h"
#include "py/runtime.h"

#include "bsp/display.h"
#include "esp_heap_caps.h"
#include "modbsp.h"
#include "modpax.h"
#include "mp_pax.h"
#include "pax_fonts.h"
#include "pax_gfx.h"
#include "pax_matrix.h"
#include "pax_orientation.h"
#include "pax_shaders.h"
#include "pax_shapes.h"
#include "pax_text.h"

// Sets PAX's (thread-local) last error. Declared in PAX's private
// pax_internal.h; used to clear the error before each call, since not every
// PAX function resets it on success.
void pax_set_err(pax_err_t ec);

#define MOD_PAX_NUM_BUF_TYPES (PAX_BUF_32_8888ARGB + 1)
#define MOD_PAX_MAX_DIM       8192

/* ============ RESOURCES ============ */

// Something allocated outside the GC heap on behalf of a Python object (a
// pax.Buffer's pixel memory, or a pax.Font loaded from a file). All of them
// are on one list, so mod_pax_vm_deinit() can free them when the VM shuts
// down. `owner` points back at the Python object so freeing it also
// invalidates the object; it is not a GC root (the GC doesn't scan this
// memory), and the object's finaliser removes the entry before the object
// itself is freed.
typedef struct mod_pax_res {
    struct mod_pax_res *prev, *next;
    mp_obj_base_t      *owner;
    void               *mem;  // Pixel memory (Buffer) or the font (Font).
    pax_buf_t           buf;  // Buffer only.
} mod_pax_res_t;

typedef struct {
    mp_obj_base_t  base;
    pax_buf_t     *buf;  // NULL once destroyed.
    mod_pax_res_t *res;  // NULL for the display framebuffer, which isn't ours.
} mod_pax_buffer_obj_t;

typedef struct {
    mp_obj_base_t     base;
    pax_font_t const *font;  // NULL once freed.
    mod_pax_res_t    *res;   // NULL for the built-in fonts.
} mod_pax_font_obj_t;

typedef struct {
    mp_obj_base_t base;
    mp_obj_t      texture;  // A pax.Buffer.
    bool          opaque;
    bool          interpolate;
} mod_pax_shader_obj_t;

extern const mp_obj_type_t mod_pax_font_type;
extern const mp_obj_type_t mod_pax_shader_type;

static mod_pax_res_t *mod_pax_res_list;
static pax_buf_t     *mod_pax_default_buf;

void mp_pax_set_default_buffer(struct pax_buf *buf) {
    mod_pax_default_buf = buf;
}

static void mod_pax_res_link(mod_pax_res_t *res, mp_obj_base_t *owner) {
    res->owner = owner;
    res->prev  = NULL;
    res->next  = mod_pax_res_list;
    if (mod_pax_res_list) {
        mod_pax_res_list->prev = res;
    }
    mod_pax_res_list = res;
}

// Unlinks and frees a resource, and invalidates the Python object that owns
// it.
static void mod_pax_res_release(mod_pax_res_t *res) {
    if (res->prev) {
        res->prev->next = res->next;
    } else {
        mod_pax_res_list = res->next;
    }
    if (res->next) {
        res->next->prev = res->prev;
    }
    if (res->owner->type == &mod_pax_buffer_type) {
        mod_pax_buffer_obj_t *self = (mod_pax_buffer_obj_t *)res->owner;
        self->buf                  = NULL;
        self->res                  = NULL;
        // bsp_display_blit() is asynchronous: the display may still be
        // reading this buffer's pixels. (Only implemented on targets that
        // track this, like Tanmatsu; on the others this returns at once.)
        if (bsp_display_get_busy()) {
            bsp_display_wait(1000);
        }
        // Frees the matrix stack and palette; not the pixels (do_free is
        // false because we pass our own memory to pax_buf_init()).
        pax_buf_destroy(&res->buf);
    } else {
        mod_pax_font_obj_t *self = (mod_pax_font_obj_t *)res->owner;
        self->font               = NULL;
        self->res                = NULL;
    }
    // Both heap_caps_aligned_calloc() (pixels) and malloc() (pax_load_font())
    // memory is released with free() on ESP-IDF.
    free(res->mem);
    free(res);
}

void mod_pax_vm_deinit(void) {
    while (mod_pax_res_list) {
        mod_pax_res_release(mod_pax_res_list);
    }
}

/* ============ ERRORS ============ */

MP_DEFINE_EXCEPTION(PaxError, Exception)

// Raises the Python equivalent of PAX's last error, if any.
static void mod_pax_check_err(void) {
    pax_err_t err = pax_get_err();
    switch (err) {
        case PAX_OK:
        case PAX_ERR_BOUNDS:
            return;
        case PAX_ERR_NOMEM:
            mp_raise_msg(&mp_type_MemoryError, MP_ERROR_TEXT("PAX: out of memory"));
        case PAX_ERR_PARAM:
        case PAX_ERR_INF:
            mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("PAX error %d (%s)"), err, pax_desc_err(err));
        default:
            mp_raise_msg_varg(&mp_type_PaxError, MP_ERROR_TEXT("PAX error %d (%s)"), err, pax_desc_err(err));
    }
}

/* ============ ARGUMENT HELPERS ============ */

// Colors are unsigned 32-bit, which doesn't fit a small int; accept any int
// and truncate it to 32 bits like a C cast would (so -1 is 0xFFFFFFFF).
static pax_col_t mod_pax_get_col(mp_obj_t obj) {
    if (mp_obj_is_small_int(obj)) {
        return (pax_col_t)MP_OBJ_SMALL_INT_VALUE(obj);
    } else if (mp_obj_is_int(obj)) {
        return (pax_col_t)mp_obj_int_get_truncated(obj);
    }
    return (pax_col_t)mp_obj_get_int(obj);  // Raises TypeError for non-ints.
}

static mp_obj_t mod_pax_new_col(pax_col_t col) {
    return mp_obj_new_int_from_uint(col);
}

static bool mod_pax_is_buffer(mp_obj_t obj) {
    return mp_obj_is_type(obj, &mod_pax_buffer_type);
}

// Returns the pax buffer of a pax.Buffer object.
static pax_buf_t *mod_pax_buffer_get(mp_obj_t obj) {
    if (!mod_pax_is_buffer(obj)) {
        mp_raise_TypeError(MP_ERROR_TEXT("expected a pax.Buffer"));
    }
    mod_pax_buffer_obj_t *self = MP_OBJ_TO_PTR(obj);
    if (self->buf == NULL) {
        mp_raise_ValueError(MP_ERROR_TEXT("pax.Buffer has been destroyed"));
    }
    return self->buf;
}

static pax_buf_t *mod_pax_default(void) {
    if (mod_pax_default_buf == NULL || mod_pax_default_buf->buf == NULL || pax_buf_get_width(mod_pax_default_buf) <= 0) {
        mp_raise_msg(&mp_type_OSError, MP_ERROR_TEXT("no display framebuffer, pass a pax.Buffer"));
    }
    return mod_pax_default_buf;
}

pax_buf_t *mod_pax_buffer_arg(mp_obj_t obj) {
    return obj == mp_const_none ? mod_pax_default() : mod_pax_buffer_get(obj);
}

static int mod_pax_get_ranged_int(mp_obj_t obj, int min, int max, const char *what) {
    mp_int_t value = mp_obj_get_int(obj);
    if (value < min || value > max) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("invalid %s %d"), what, (int)value);
    }
    return (int)value;
}

static pax_orientation_t mod_pax_get_orientation(mp_obj_t obj) {
    return (pax_orientation_t)mod_pax_get_ranged_int(obj, PAX_O_UPRIGHT, PAX_O_ROT_CW_FLIP_H, "orientation");
}

static pax_align_t mod_pax_get_align(mp_obj_t obj) {
    return (pax_align_t)mod_pax_get_ranged_int(obj, PAX_ALIGN_BEGIN, PAX_ALIGN_END, "alignment");
}

static pax_buf_type_t mod_pax_get_buf_type(mp_obj_t obj) {
    return (pax_buf_type_t)mod_pax_get_ranged_int(obj, 0, MOD_PAX_NUM_BUF_TYPES - 1, "buffer type");
}

// Reads a tuple/list of exactly `n` numbers.
static void mod_pax_get_floats(mp_obj_t seq, size_t n, float *out) {
    size_t    len;
    mp_obj_t *items;
    mp_obj_get_array(seq, &len, &items);
    if (len != n) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("expected a sequence of %d numbers"), (int)n);
    }
    for (size_t i = 0; i < n; i++) {
        out[i] = mp_obj_get_float(items[i]);
    }
}

static void mod_pax_get_ints(mp_obj_t seq, size_t n, int *out) {
    size_t    len;
    mp_obj_t *items;
    mp_obj_get_array(seq, &len, &items);
    if (len != n) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("expected a sequence of %d ints"), (int)n);
    }
    for (size_t i = 0; i < n; i++) {
        out[i] = mp_obj_get_int(items[i]);
    }
}

static mp_obj_t mod_pax_new_floats(size_t n, const float *values) {
    mp_obj_t items[8];
    for (size_t i = 0; i < n; i++) {
        items[i] = mp_obj_new_float(values[i]);
    }
    return mp_obj_new_tuple(n, items);
}

static mp_obj_t mod_pax_new_ints(size_t n, const int *values) {
    mp_obj_t items[8];
    for (size_t i = 0; i < n; i++) {
        items[i] = mp_obj_new_int(values[i]);
    }
    return mp_obj_new_tuple(n, items);
}

static matrix_2d_t mod_pax_get_matrix(mp_obj_t seq) {
    matrix_2d_t m;
    mod_pax_get_floats(seq, 6, m.arr);
    return m;
}

static mp_obj_t mod_pax_new_matrix(matrix_2d_t m) {
    return mod_pax_new_floats(6, m.arr);
}

static pax_vec2f mod_pax_get_vec2f(mp_obj_t seq) {
    pax_vec2f v;
    mod_pax_get_floats(seq, 2, &v.x);
    return v;
}

static mp_obj_t mod_pax_new_vec2f(pax_vec2f v) {
    return mod_pax_new_floats(2, &v.x);
}

static pax_rectf mod_pax_get_rectf(mp_obj_t seq) {
    pax_rectf r;
    mod_pax_get_floats(seq, 4, &r.x);
    return r;
}

static mp_obj_t mod_pax_new_rectf(pax_rectf r) {
    return mod_pax_new_floats(4, &r.x);
}

static pax_vec2i mod_pax_get_vec2i(mp_obj_t seq) {
    pax_vec2i v;
    mod_pax_get_ints(seq, 2, &v.x);
    return v;
}

static mp_obj_t mod_pax_new_vec2i(pax_vec2i v) {
    return mod_pax_new_ints(2, &v.x);
}

static pax_recti mod_pax_get_recti(mp_obj_t seq) {
    pax_recti r;
    mod_pax_get_ints(seq, 4, &r.x);
    return r;
}

static mp_obj_t mod_pax_new_recti(pax_recti r) {
    return mod_pax_new_ints(4, &r.x);
}

// Reads a sequence of (x, y) points into a temporary GC array (freed by the
// caller, or by the GC if an exception intervenes). Requires at least
// `min_points` points.
static pax_vec2f *mod_pax_get_points(mp_obj_t seq, size_t min_points, size_t *n_out) {
    size_t    n;
    mp_obj_t *items;
    mp_obj_get_array(seq, &n, &items);
    if (n < min_points) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("need at least %d points"), (int)min_points);
    }
    pax_vec2f *points = m_new(pax_vec2f, n ? n : 1);
    for (size_t i = 0; i < n; i++) {
        points[i] = mod_pax_get_vec2f(items[i]);
    }
    *n_out = n;
    return points;
}

static mp_obj_t mod_pax_new_points(size_t n, const pax_vec2f *points) {
    mp_obj_t list = mp_obj_new_list(n, NULL);
    for (size_t i = 0; i < n; i++) {
        mp_obj_list_store(list, MP_OBJ_NEW_SMALL_INT(i), mod_pax_new_vec2f(points[i]));
    }
    return list;
}

static pax_font_t const *mod_pax_get_font(mp_obj_t obj) {
    if (obj == mp_const_none) {
        return PAX_FONT_DEFAULT;
    }
    if (!mp_obj_is_type(obj, &mod_pax_font_type)) {
        mp_raise_TypeError(MP_ERROR_TEXT("expected a pax.Font"));
    }
    mod_pax_font_obj_t *self = MP_OBJ_TO_PTR(obj);
    if (self->font == NULL) {
        mp_raise_ValueError(MP_ERROR_TEXT("pax.Font has been freed"));
    }
    return self->font;
}

// Builds a texture shader from a pax.Shader, or from a bare pax.Buffer
// (which means PAX_SHADER_TEXTURE(buf)). Returns NULL for None (PAX then
// draws without a shader).
static pax_shader_t const *mod_pax_get_shader(mp_obj_t obj, pax_shader_t *out) {
    if (obj == mp_const_none) {
        return NULL;
    }
    mp_obj_t texture     = obj;
    bool     opaque      = false;
    bool     interpolate = true;
    if (mp_obj_is_type(obj, &mod_pax_shader_type)) {
        mod_pax_shader_obj_t *shader = MP_OBJ_TO_PTR(obj);
        texture                      = shader->texture;
        opaque                       = shader->opaque;
        interpolate                  = shader->interpolate;
    } else if (!mod_pax_is_buffer(obj)) {
        mp_raise_TypeError(MP_ERROR_TEXT("expected a pax.Shader or pax.Buffer"));
    }
    *out = (pax_shader_t){
        .schema_version    = 1,
        .schema_complement = (uint8_t)~1,
        .renderer_id       = PAX_RENDERER_ID_SWR,
        .promise_callback  = NULL,
        .callback          = interpolate ? (void *)pax_shader_texture_aa : (void *)pax_shader_texture,
        .callback_args     = mod_pax_buffer_get(texture),
        .alpha_promise_0   = true,
        .alpha_promise_255 = opaque,
    };
    return out;
}

// Size of the pixel data of a buffer in bytes. (pax_buf_get_size() computes
// this in int, which could overflow for very large buffers.)
static size_t mod_pax_buf_bytes(pax_buf_t const *buf) {
    return ((size_t)buf->type_info.bpp * (size_t)buf->width * (size_t)buf->height + 7) / 8;
}

/* ============ BUFFER FUNCTION TYPE ============ */

enum {
    // fn is a mod_pax_custom_fn_t, which parses the arguments itself.
    MOD_PAX_KIND_CUSTOM,
    // fn is void pax_xxx(pax_buf_t *, pax_col_t, float * (n_max - 1)).
    MOD_PAX_KIND_COLOR_FLOATS,
    // fn is void pax_shade_xxx(pax_buf_t *, pax_col_t, pax_shader_t const *,
    // uvs const *, float * (n_max - 3)), uvs being n_uv points.
    MOD_PAX_KIND_SHADE,
};

// The function's own first argument is a pax.Buffer (blit, draw_sprite, ...).
#define MOD_PAX_FLAG_TAKES_BUF 0x01

typedef struct {
    mp_obj_base_t base;
    void const   *fn;
    uint8_t       kind;
    uint8_t       n_min;  // Number of arguments, excluding the target buffer.
    uint8_t       n_max;
    uint8_t       flags;
    uint8_t       n_uv;  // MOD_PAX_KIND_SHADE: number of UV points.
} mod_pax_fun_obj_t;

typedef mp_obj_t (*mod_pax_custom_fn_t)(pax_buf_t *buf, size_t n_args, mp_obj_t const *args);

typedef void (*mod_pax_cf3_t)(pax_buf_t *, pax_col_t, float, float, float);
typedef void (*mod_pax_cf4_t)(pax_buf_t *, pax_col_t, float, float, float, float);
typedef void (*mod_pax_cf5_t)(pax_buf_t *, pax_col_t, float, float, float, float, float);
typedef void (*mod_pax_cf6_t)(pax_buf_t *, pax_col_t, float, float, float, float, float, float);
typedef void (*mod_pax_cf8_t)(pax_buf_t *, pax_col_t, float, float, float, float, float, float, float, float);

typedef pax_shader_t const mod_pax_sh_t;
typedef void (*mod_pax_sh3_t)(pax_buf_t *, pax_col_t, mod_pax_sh_t *, void const *, float, float, float);
typedef void (*mod_pax_sh4_t)(pax_buf_t *, pax_col_t, mod_pax_sh_t *, void const *, float, float, float, float);
typedef void (*mod_pax_sh5_t)(pax_buf_t *, pax_col_t, mod_pax_sh_t *, void const *, float, float, float, float, float);
typedef void (*mod_pax_sh6_t)(
    pax_buf_t *, pax_col_t, mod_pax_sh_t *, void const *, float, float, float, float, float, float
);

static mp_obj_t mod_pax_call_color_floats(void const *fn, pax_buf_t *buf, size_t n_args, mp_obj_t const *args) {
    pax_col_t col = mod_pax_get_col(args[0]);
    float     f[8];
    for (size_t i = 1; i < n_args; i++) {
        f[i - 1] = mp_obj_get_float(args[i]);
    }
    switch (n_args - 1) {
        case 3: ((mod_pax_cf3_t)fn)(buf, col, f[0], f[1], f[2]); break;
        case 4: ((mod_pax_cf4_t)fn)(buf, col, f[0], f[1], f[2], f[3]); break;
        case 5: ((mod_pax_cf5_t)fn)(buf, col, f[0], f[1], f[2], f[3], f[4]); break;
        case 6: ((mod_pax_cf6_t)fn)(buf, col, f[0], f[1], f[2], f[3], f[4], f[5]); break;
        case 8: ((mod_pax_cf8_t)fn)(buf, col, f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7]); break;
    }
    return mp_const_none;
}

// shade_xxx(color, shader, uvs, floats...): uvs is None for the default UVs
// or a flat sequence of n_uv (u, v) pairs.
static mp_obj_t mod_pax_call_shade(
    void const *fn, uint8_t n_uv, pax_buf_t *buf, size_t n_args, mp_obj_t const *args
) {
    pax_col_t           col = mod_pax_get_col(args[0]);
    pax_shader_t        shader_storage;
    pax_shader_t const *shader = mod_pax_get_shader(args[1], &shader_storage);
    float               uv[8];
    void const         *uvs = NULL;
    if (args[2] != mp_const_none) {
        mod_pax_get_floats(args[2], 2 * n_uv, uv);
        uvs = uv;
    }
    float f[6];
    for (size_t i = 3; i < n_args; i++) {
        f[i - 3] = mp_obj_get_float(args[i]);
    }
    switch (n_args - 3) {
        case 3: ((mod_pax_sh3_t)fn)(buf, col, shader, uvs, f[0], f[1], f[2]); break;
        case 4: ((mod_pax_sh4_t)fn)(buf, col, shader, uvs, f[0], f[1], f[2], f[3]); break;
        case 5: ((mod_pax_sh5_t)fn)(buf, col, shader, uvs, f[0], f[1], f[2], f[3], f[4]); break;
        case 6: ((mod_pax_sh6_t)fn)(buf, col, shader, uvs, f[0], f[1], f[2], f[3], f[4], f[5]); break;
    }
    return mp_const_none;
}

static mp_obj_t mod_pax_fun_call(mp_obj_t self_in, size_t n_args, size_t n_kw, mp_obj_t const *args) {
    mod_pax_fun_obj_t const *self = MP_OBJ_TO_PTR(self_in);

    // Find the target buffer: buf= keyword, else a leading pax.Buffer, else
    // the display framebuffer.
    pax_buf_t *buf = NULL;
    for (size_t i = 0; i < n_kw; i++) {
        mp_obj_t key = args[n_args + 2 * i];
        if (!mp_obj_is_qstr(key) || MP_OBJ_QSTR_VALUE(key) != MP_QSTR_buf) {
            mp_raise_TypeError(MP_ERROR_TEXT("unexpected keyword argument"));
        }
        buf = mod_pax_buffer_arg(args[n_args + 2 * i + 1]);
    }
    if (buf == NULL && n_args > 0 && mod_pax_is_buffer(args[0]) &&
        (!(self->flags & MOD_PAX_FLAG_TAKES_BUF) || (n_args > 1 && mod_pax_is_buffer(args[1])))) {
        buf = mod_pax_buffer_get(args[0]);
        args++;
        n_args--;
    }
    if (n_args < self->n_min || n_args > self->n_max) {
        if (self->n_min == self->n_max) {
            mp_raise_msg_varg(&mp_type_TypeError, MP_ERROR_TEXT("function takes %d positional arguments but %d were given"),
                              self->n_min, (int)n_args);
        }
        mp_raise_msg_varg(&mp_type_TypeError,
                          MP_ERROR_TEXT("function takes %d to %d positional arguments but %d were given"),
                          self->n_min, self->n_max, (int)n_args);
    }
    if (buf == NULL) {
        buf = mod_pax_default();
    }

    pax_set_err(PAX_OK);
    mp_obj_t ret;
    switch (self->kind) {
        case MOD_PAX_KIND_COLOR_FLOATS: ret = mod_pax_call_color_floats(self->fn, buf, n_args, args); break;
        case MOD_PAX_KIND_SHADE: ret = mod_pax_call_shade(self->fn, self->n_uv, buf, n_args, args); break;
        default: ret = ((mod_pax_custom_fn_t)self->fn)(buf, n_args, args); break;
    }
    mod_pax_check_err();
    return ret;
}

static MP_DEFINE_CONST_OBJ_TYPE(
    mod_pax_fun_type,
    MP_QSTR_function,
    MP_TYPE_FLAG_BINDS_SELF,
    call, mod_pax_fun_call
    );

// A shape function taking a color and n floats, bound straight to pax_<name>.
#define MOD_PAX_CF(name, n) \
    static mod_pax_fun_obj_t const mod_pax_##name##_obj = { \
        {&mod_pax_fun_type}, (void const *)pax_##name, MOD_PAX_KIND_COLOR_FLOATS, (n) + 1, (n) + 1, 0, 0}

// A shader function taking a color, shader, n_uv UV points and n floats,
// bound straight to pax_<name>.
#define MOD_PAX_SHADE(name, n, n_uv) \
    static mod_pax_fun_obj_t const mod_pax_##name##_obj = { \
        {&mod_pax_fun_type}, (void const *)pax_##name, MOD_PAX_KIND_SHADE, (n) + 3, (n) + 3, 0, (n_uv)}

// A buffer function with a hand-written body, which receives the target
// buffer and its own n_min..n_max arguments:
//   MOD_PAX_FN(name, n_min, n_max, flags) { ...body... }
#define MOD_PAX_FN(name, n_min, n_max, flags) \
    static mp_obj_t mod_pax_##name(pax_buf_t *buf, size_t n_args, mp_obj_t const *args); \
    static mod_pax_fun_obj_t const mod_pax_##name##_obj = { \
        {&mod_pax_fun_type}, (void const *)mod_pax_##name, MOD_PAX_KIND_CUSTOM, (n_min), (n_max), (flags), 0}; \
    static mp_obj_t mod_pax_##name(pax_buf_t *buf, size_t n_args, mp_obj_t const *args)

/* ============ BUFFER: INFORMATION AND SETTINGS ============ */

MOD_PAX_FN(buf_get_width, 0, 0, 0) {
    return MP_OBJ_NEW_SMALL_INT(pax_buf_get_width(buf));
}

MOD_PAX_FN(buf_get_height, 0, 0, 0) {
    return MP_OBJ_NEW_SMALL_INT(pax_buf_get_height(buf));
}

MOD_PAX_FN(buf_get_dims, 0, 0, 0) {
    return mod_pax_new_vec2i(pax_buf_get_dims(buf));
}

MOD_PAX_FN(buf_get_width_raw, 0, 0, 0) {
    return MP_OBJ_NEW_SMALL_INT(pax_buf_get_width_raw(buf));
}

MOD_PAX_FN(buf_get_height_raw, 0, 0, 0) {
    return MP_OBJ_NEW_SMALL_INT(pax_buf_get_height_raw(buf));
}

MOD_PAX_FN(buf_get_dims_raw, 0, 0, 0) {
    return mod_pax_new_vec2i(pax_buf_get_dims_raw(buf));
}

MOD_PAX_FN(buf_get_type, 0, 0, 0) {
    return MP_OBJ_NEW_SMALL_INT(pax_buf_get_type(buf));
}

MOD_PAX_FN(buf_get_size, 0, 0, 0) {
    return mp_obj_new_int_from_uint(mod_pax_buf_bytes(buf));
}

MOD_PAX_FN(buf_set_orientation, 1, 1, 0) {
    pax_buf_set_orientation(buf, mod_pax_get_orientation(args[0]));
    return mp_const_none;
}

MOD_PAX_FN(buf_get_orientation, 0, 0, 0) {
    return MP_OBJ_NEW_SMALL_INT(pax_buf_get_orientation(buf));
}

MOD_PAX_FN(buf_reversed, 1, 1, 0) {
    pax_buf_reversed(buf, mp_obj_is_true(args[0]));
    return mp_const_none;
}

// Not in the C API (there is no getter); reads buf->reverse_endianness.
MOD_PAX_FN(buf_get_reversed, 0, 0, 0) {
    return mp_obj_new_bool(buf->reverse_endianness);
}

// buf_set_palette(colors): the palette is copied. At least one color is
// required, because PAX's palette lookup falls back to entry 0.
MOD_PAX_FN(buf_set_palette, 1, 1, 0) {
    size_t    n;
    mp_obj_t *items;
    mp_obj_get_array(args[0], &n, &items);
    if (n == 0) {
        mp_raise_ValueError(MP_ERROR_TEXT("palette can't be empty"));
    }
    pax_col_t *palette = m_new(pax_col_t, n);
    for (size_t i = 0; i < n; i++) {
        palette[i] = mod_pax_get_col(items[i]);
    }
    pax_buf_set_palette(buf, palette, n);
    m_del(pax_col_t, palette, n);
    return mp_const_none;
}

MOD_PAX_FN(buf_get_palette, 0, 0, 0) {
    size_t           n       = 0;
    pax_col_t const *palette = pax_buf_get_palette(buf, &n);
    if (palette == NULL) {
        return mp_const_none;
    }
    mp_obj_t list = mp_obj_new_list(n, NULL);
    for (size_t i = 0; i < n; i++) {
        mp_obj_list_store(list, MP_OBJ_NEW_SMALL_INT(i), mod_pax_new_col(palette[i]));
    }
    return list;
}

// Returns the (offset, length) byte range of the pixel data selected by the
// optional offset/length arguments, raising if it doesn't fit.
static void mod_pax_pixel_range(pax_buf_t *buf, mp_obj_t offset_in, mp_obj_t length_in, size_t *offset_out,
                                size_t *length_out) {
    size_t   size   = mod_pax_buf_bytes(buf);
    mp_int_t offset = offset_in == MP_OBJ_NULL ? 0 : mp_obj_get_int(offset_in);
    if (offset < 0 || (size_t)offset > size) {
        mp_raise_ValueError(MP_ERROR_TEXT("offset out of range"));
    }
    size_t length = size - offset;
    if (length_in != MP_OBJ_NULL && length_in != mp_const_none) {
        mp_int_t l = mp_obj_get_int(length_in);
        if (l < 0 || (size_t)l > length) {
            mp_raise_ValueError(MP_ERROR_TEXT("length out of range"));
        }
        length = l;
    }
    *offset_out = offset;
    *length_out = length;
}

// buf_get_pixels(offset=0, length=None) -> bytes: a copy of (part of) the
// raw pixel data, in the format described in PAX's docs/pixelformat.md.
MOD_PAX_FN(buf_get_pixels, 0, 2, 0) {
    size_t offset, length;
    mod_pax_pixel_range(buf, n_args > 0 ? args[0] : MP_OBJ_NULL, n_args > 1 ? args[1] : MP_OBJ_NULL, &offset, &length);
    return mp_obj_new_bytes((uint8_t const *)pax_buf_get_pixels(buf) + offset, length);
}

// buf_set_pixels(data, offset=0): copies raw pixel data into the buffer.
MOD_PAX_FN(buf_set_pixels, 1, 2, 0) {
    mp_buffer_info_t info;
    mp_get_buffer_raise(args[0], &info, MP_BUFFER_READ);
    size_t offset, length;
    mod_pax_pixel_range(buf, n_args > 1 ? args[1] : MP_OBJ_NULL, MP_OBJ_NULL, &offset, &length);
    if (info.len > length) {
        mp_raise_ValueError(MP_ERROR_TEXT("data doesn't fit in the buffer"));
    }
    memcpy((uint8_t *)pax_buf_get_pixels_rw(buf) + offset, info.buf, info.len);
    pax_mark_dirty0(buf);
    return mp_const_none;
}

/* ============ BUFFER: CLIPPING AND DIRTY AREA ============ */

MOD_PAX_FN(clip, 4, 4, 0) {
    pax_clip(buf, mp_obj_get_int(args[0]), mp_obj_get_int(args[1]), mp_obj_get_int(args[2]), mp_obj_get_int(args[3]));
    return mp_const_none;
}

MOD_PAX_FN(set_clip, 1, 1, 0) {
    pax_set_clip(buf, mod_pax_get_recti(args[0]));
    return mp_const_none;
}

MOD_PAX_FN(get_clip, 0, 0, 0) {
    return mod_pax_new_recti(pax_get_clip(buf));
}

MOD_PAX_FN(noclip, 0, 0, 0) {
    pax_noclip(buf);
    return mp_const_none;
}

MOD_PAX_FN(is_dirty, 0, 0, 0) {
    return mp_obj_new_bool(pax_is_dirty(buf));
}

MOD_PAX_FN(get_dirty, 0, 0, 0) {
    return mod_pax_new_recti(pax_get_dirty(buf));
}

MOD_PAX_FN(mark_clean, 0, 0, 0) {
    pax_mark_clean(buf);
    return mp_const_none;
}

MOD_PAX_FN(mark_dirty0, 0, 0, 0) {
    pax_mark_dirty0(buf);
    return mp_const_none;
}

MOD_PAX_FN(mark_dirty1, 2, 2, 0) {
    pax_mark_dirty1(buf, mp_obj_get_int(args[0]), mp_obj_get_int(args[1]));
    return mp_const_none;
}

MOD_PAX_FN(mark_dirty2, 4, 4, 0) {
    pax_mark_dirty2(buf, mp_obj_get_int(args[0]), mp_obj_get_int(args[1]), mp_obj_get_int(args[2]),
                    mp_obj_get_int(args[3]));
    return mp_const_none;
}

/* ============ BUFFER: MATRIX STACK ============ */

MOD_PAX_FN(apply_2d, 1, 1, 0) {
    pax_apply_2d(buf, mod_pax_get_matrix(args[0]));
    return mp_const_none;
}

MOD_PAX_FN(push_2d, 0, 0, 0) {
    pax_push_2d(buf);
    return mp_const_none;
}

MOD_PAX_FN(pop_2d, 0, 0, 0) {
    pax_pop_2d(buf);
    return mp_const_none;
}

// reset_2d(full=False): full is RESET_TOP (0) or RESET_ALL (1).
MOD_PAX_FN(reset_2d, 0, 1, 0) {
    pax_reset_2d(buf, n_args > 0 && mp_obj_is_true(args[0]));
    return mp_const_none;
}

// Not in the C API: returns the current (top of stack) matrix.
MOD_PAX_FN(get_2d, 0, 0, 0) {
    return mod_pax_new_matrix(buf->stack_2d.value);
}

/* ============ BUFFER: PIXELS ============ */

MOD_PAX_FN(set_pixel, 3, 3, 0) {
    pax_set_pixel(buf, mod_pax_get_col(args[0]), mp_obj_get_int(args[1]), mp_obj_get_int(args[2]));
    return mp_const_none;
}

MOD_PAX_FN(merge_pixel, 3, 3, 0) {
    pax_merge_pixel(buf, mod_pax_get_col(args[0]), mp_obj_get_int(args[1]), mp_obj_get_int(args[2]));
    return mp_const_none;
}

MOD_PAX_FN(get_pixel, 2, 2, 0) {
    return mod_pax_new_col(pax_get_pixel(buf, mp_obj_get_int(args[0]), mp_obj_get_int(args[1])));
}

MOD_PAX_FN(set_pixel_raw, 3, 3, 0) {
    pax_set_pixel_raw(buf, mod_pax_get_col(args[0]), mp_obj_get_int(args[1]), mp_obj_get_int(args[2]));
    return mp_const_none;
}

MOD_PAX_FN(get_pixel_raw, 2, 2, 0) {
    return mod_pax_new_col(pax_get_pixel_raw(buf, mp_obj_get_int(args[0]), mp_obj_get_int(args[1])));
}

MOD_PAX_FN(background, 1, 1, 0) {
    pax_background(buf, mod_pax_get_col(args[0]));
    return mp_const_none;
}

MOD_PAX_FN(buf_scroll, 3, 3, 0) {
    pax_buf_scroll(buf, mod_pax_get_col(args[0]), mp_obj_get_int(args[1]), mp_obj_get_int(args[2]));
    return mp_const_none;
}

/* ============ BUFFER: BLITS, SPRITES AND IMAGES ============ */

// PAX doesn't check the source rectangle of the *_sized blits against the
// source buffer: the software renderer (swr_blit_impl() in
// renderer/pax_renderer_soft.c) only clamps the copy size to the source
// dimensions, so a source offset can make it read past the end. This
// replays the coordinate transforms PAX applies before dispatching
// (pax_blit_rot_sized() and friends in shapes/pax_misc.c), and then checks
// that the area the renderer will read lies within the W x H source.
static void mod_pax_check_src_rect(pax_buf_t const *base, bool is_raw, int top_orientation, int W, int H, int x, int y,
                                   int rot, int top_x, int top_y, int top_w, int top_h) {
    if (top_x < 0 || top_y < 0 || top_w < 0 || top_h < 0) {
        mp_raise_ValueError(MP_ERROR_TEXT("negative source rectangle"));
    }
    if (is_raw) {
        // pax_blit_raw_rot_sized()
        if (rot & 1) {
            int tmp = top_x;
            top_x   = top_y;
            top_y   = tmp;
            tmp     = top_w;
            top_w   = top_h;
            top_h   = tmp;
        }
    } else {
        // pax_blit_rot_sized() / pax_draw_sprite_rot_sized()
        if (rot & 4) {
            rot = ((rot - top_orientation) & 3) | 4;
        } else {
            rot = (rot + top_orientation) & 3;
        }
        if ((rot ^ top_orientation) & 1) {
            int tmp = top_x;
            top_x   = top_y;
            top_y   = tmp;
            tmp     = top_w;
            top_w   = top_h;
            top_h   = tmp;
        }
    }
    pax_recti r = pax_orient_det_recti(base, (pax_recti){x, y, top_w, top_h});
    int       w = abs(r.w), h = abs(r.h);
    if (!is_raw) {
        rot = ((rot + base->orientation) & 3) | (rot & 4);
    }
    // swr_blit_impl(): the copy is w x h (clamped to the source), starting at
    // (top_x, top_y), with x and y swapped for odd orientations.
    bool ok;
    if (rot & 1) {
        ok = top_x + (h < W ? h : W) <= W && top_y + (w < H ? w : H) <= H;
    } else {
        ok = top_x + (w < W ? w : W) <= W && top_y + (h < H ? h : H) <= H;
    }
    if (!ok) {
        mp_raise_ValueError(MP_ERROR_TEXT("source rectangle exceeds the source buffer"));
    }
}

// blit/draw_sprite[_rot][_sized](top, x, y[, rot][, top_x, top_y, top_w, top_h])
static mp_obj_t mod_pax_blit_common(pax_buf_t *base, mp_obj_t const *args, bool sprite, bool rot, bool sized) {
    pax_buf_t        *top = mod_pax_buffer_get(args[0]);
    int               x   = mp_obj_get_int(args[1]);
    int               y   = mp_obj_get_int(args[2]);
    size_t            i   = 3;
    pax_orientation_t o   = PAX_O_UPRIGHT;
    if (rot) {
        o = mod_pax_get_orientation(args[i++]);
    }
    int top_x = 0, top_y = 0, top_w, top_h;
    if (sized) {
        top_x = mp_obj_get_int(args[i]);
        top_y = mp_obj_get_int(args[i + 1]);
        top_w = mp_obj_get_int(args[i + 2]);
        top_h = mp_obj_get_int(args[i + 3]);
        mod_pax_check_src_rect(base, false, top->orientation, top->width, top->height, x, y, o, top_x, top_y, top_w,
                               top_h);
    } else {
        pax_vec2i dims = pax_buf_get_dims(top);
        top_w          = dims.x;
        top_h          = dims.y;
    }
    if (sprite) {
        pax_draw_sprite_rot_sized(base, top, x, y, o, top_x, top_y, top_w, top_h);
    } else {
        pax_blit_rot_sized(base, top, x, y, o, top_x, top_y, top_w, top_h);
    }
    return mp_const_none;
}

MOD_PAX_FN(blit, 3, 3, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_blit_common(buf, args, false, false, false);
}

MOD_PAX_FN(blit_rot, 4, 4, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_blit_common(buf, args, false, true, false);
}

MOD_PAX_FN(blit_sized, 7, 7, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_blit_common(buf, args, false, false, true);
}

MOD_PAX_FN(blit_rot_sized, 8, 8, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_blit_common(buf, args, false, true, true);
}

MOD_PAX_FN(draw_sprite, 3, 3, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_blit_common(buf, args, true, false, false);
}

MOD_PAX_FN(draw_sprite_rot, 4, 4, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_blit_common(buf, args, true, true, false);
}

MOD_PAX_FN(draw_sprite_sized, 7, 7, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_blit_common(buf, args, true, false, true);
}

MOD_PAX_FN(draw_sprite_rot_sized, 8, 8, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_blit_common(buf, args, true, true, true);
}

// blit_raw[_rot][_sized](data, width, height, x, y[, rot][, top_x, top_y,
// top_w, top_h]): data holds width x height pixels in the target buffer's
// own pixel format (C: top + top_dims).
static mp_obj_t mod_pax_blit_raw_common(pax_buf_t *base, mp_obj_t const *args, bool rot, bool sized) {
    mp_buffer_info_t info;
    mp_get_buffer_raise(args[0], &info, MP_BUFFER_READ);
    int W = mp_obj_get_int(args[1]);
    int H = mp_obj_get_int(args[2]);
    if (W <= 0 || H <= 0 || W > MOD_PAX_MAX_DIM || H > MOD_PAX_MAX_DIM) {
        mp_raise_ValueError(MP_ERROR_TEXT("invalid source dimensions"));
    }
    if (info.len < ((size_t)base->type_info.bpp * W * H + 7) / 8) {
        mp_raise_ValueError(MP_ERROR_TEXT("data is too small for the source dimensions"));
    }
    int               x = mp_obj_get_int(args[3]);
    int               y = mp_obj_get_int(args[4]);
    size_t            i = 5;
    pax_orientation_t o = PAX_O_UPRIGHT;
    if (rot) {
        o = mod_pax_get_orientation(args[i++]);
    }
    int top_x = 0, top_y = 0, top_w = W, top_h = H;
    if (sized) {
        top_x = mp_obj_get_int(args[i]);
        top_y = mp_obj_get_int(args[i + 1]);
        top_w = mp_obj_get_int(args[i + 2]);
        top_h = mp_obj_get_int(args[i + 3]);
        mod_pax_check_src_rect(base, true, PAX_O_UPRIGHT, W, H, x, y, o, top_x, top_y, top_w, top_h);
    }
    pax_blit_raw_rot_sized(base, info.buf, (pax_vec2i){W, H}, x, y, o, top_x, top_y, top_w, top_h);
    return mp_const_none;
}

MOD_PAX_FN(blit_raw, 5, 5, 0) {
    return mod_pax_blit_raw_common(buf, args, false, false);
}

MOD_PAX_FN(blit_raw_rot, 6, 6, 0) {
    return mod_pax_blit_raw_common(buf, args, true, false);
}

MOD_PAX_FN(blit_raw_sized, 9, 9, 0) {
    return mod_pax_blit_raw_common(buf, args, false, true);
}

MOD_PAX_FN(blit_raw_rot_sized, 10, 10, 0) {
    return mod_pax_blit_raw_common(buf, args, true, true);
}

// scaled_image[_rot][_op](top, x, y, width, height[, rot])
static mp_obj_t mod_pax_scaled_image_common(pax_buf_t *base, size_t n_args, mp_obj_t const *args, bool op) {
    pax_buf_t *top = mod_pax_buffer_get(args[0]);
    int        x = mp_obj_get_int(args[1]), y = mp_obj_get_int(args[2]);
    float      w = mp_obj_get_float(args[3]), h = mp_obj_get_float(args[4]);
    if (n_args > 5) {
        pax_orientation_t o = mod_pax_get_orientation(args[5]);
        (op ? pax_scaled_image_rot_op : pax_scaled_image_rot)(base, top, x, y, w, h, o);
    } else {
        (op ? pax_scaled_image_op : pax_scaled_image)(base, top, x, y, w, h);
    }
    return mp_const_none;
}

MOD_PAX_FN(scaled_image, 5, 5, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_scaled_image_common(buf, n_args, args, false);
}

MOD_PAX_FN(scaled_image_rot, 6, 6, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_scaled_image_common(buf, n_args, args, false);
}

MOD_PAX_FN(scaled_image_op, 5, 5, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_scaled_image_common(buf, n_args, args, true);
}

MOD_PAX_FN(scaled_image_rot_op, 6, 6, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_scaled_image_common(buf, n_args, args, true);
}

// draw_image[_sized][_op](image, x, y[, width, height])
static mp_obj_t mod_pax_draw_image_common(pax_buf_t *base, size_t n_args, mp_obj_t const *args, bool op) {
    pax_buf_t *image = mod_pax_buffer_get(args[0]);
    float      x = mp_obj_get_float(args[1]), y = mp_obj_get_float(args[2]);
    if (n_args > 3) {
        float w = mp_obj_get_float(args[3]), h = mp_obj_get_float(args[4]);
        (op ? pax_draw_image_sized_op : pax_draw_image_sized)(base, image, x, y, w, h);
    } else {
        (op ? pax_draw_image_op : pax_draw_image)(base, image, x, y);
    }
    return mp_const_none;
}

MOD_PAX_FN(draw_image, 3, 3, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_draw_image_common(buf, n_args, args, false);
}

MOD_PAX_FN(draw_image_sized, 5, 5, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_draw_image_common(buf, n_args, args, false);
}

MOD_PAX_FN(draw_image_op, 3, 3, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_draw_image_common(buf, n_args, args, true);
}

MOD_PAX_FN(draw_image_sized_op, 5, 5, MOD_PAX_FLAG_TAKES_BUF) {
    return mod_pax_draw_image_common(buf, n_args, args, true);
}

/* ============ BUFFER: SHAPES ============ */

// pax_rects.h
MOD_PAX_CF(simple_rect, 4);
MOD_PAX_CF(draw_rect, 4);
MOD_PAX_CF(draw_round_rect, 5);
MOD_PAX_CF(draw_round_rect4, 8);
MOD_PAX_CF(outline_rect, 4);
MOD_PAX_CF(outline_round_rect, 5);
MOD_PAX_CF(outline_round_rect4, 8);
MOD_PAX_SHADE(shade_rect, 4, 4);
MOD_PAX_SHADE(shade_outline_rect, 4, 4);

// pax_tris.h
MOD_PAX_CF(simple_tri, 6);
MOD_PAX_CF(draw_tri, 6);
MOD_PAX_CF(outline_tri, 6);
MOD_PAX_SHADE(shade_tri, 6, 3);
MOD_PAX_SHADE(shade_outline_tri, 6, 3);

// pax_circles.h
MOD_PAX_CF(simple_circle, 3);
MOD_PAX_CF(draw_circle, 3);
MOD_PAX_CF(draw_hollow_circle, 4);
MOD_PAX_CF(outline_circle, 3);
MOD_PAX_CF(outline_hollow_circle, 4);
MOD_PAX_SHADE(shade_circle, 3, 4);
MOD_PAX_SHADE(shade_outline_circle, 3, 4);

// pax_arcs.h
MOD_PAX_CF(simple_arc, 5);
MOD_PAX_CF(draw_arc, 5);
MOD_PAX_CF(draw_hollow_arc, 6);
MOD_PAX_CF(draw_round_hollow_arc, 6);
MOD_PAX_CF(outline_arc, 5);
MOD_PAX_CF(outline_hollow_arc, 6);
MOD_PAX_CF(outline_round_hollow_arc, 6);
MOD_PAX_SHADE(shade_arc, 5, 4);
MOD_PAX_SHADE(shade_outline_arc, 5, 4);

// pax_lines.h
MOD_PAX_CF(simple_line, 4);
MOD_PAX_CF(draw_line, 4);
MOD_PAX_CF(draw_thick_line, 5);
MOD_PAX_SHADE(shade_line, 4, 2);

// draw_bezier(color, x0, y0, x1, y1, x2, y2, x3, y3)
MOD_PAX_FN(draw_bezier, 9, 9, 0) {
    pax_4vec2f ctl;
    for (size_t i = 0; i < 8; i++) {
        (&ctl.x0)[i] = mp_obj_get_float(args[1 + i]);
    }
    pax_draw_bezier(buf, mod_pax_get_col(args[0]), ctl);
    return mp_const_none;
}

// draw_bezier_part(color, x0, y0, x1, y1, x2, y2, x3, y3, from, to)
MOD_PAX_FN(draw_bezier_part, 11, 11, 0) {
    pax_4vec2f ctl;
    for (size_t i = 0; i < 8; i++) {
        (&ctl.x0)[i] = mp_obj_get_float(args[1 + i]);
    }
    pax_draw_bezier_part(buf, mod_pax_get_col(args[0]), ctl, mp_obj_get_float(args[9]), mp_obj_get_float(args[10]));
    return mp_const_none;
}

// outline_shape(color, points)
MOD_PAX_FN(outline_shape, 2, 2, 0) {
    size_t     n;
    pax_vec2f *points = mod_pax_get_points(args[1], 1, &n);
    pax_outline_shape(buf, mod_pax_get_col(args[0]), n, points);
    m_del(pax_vec2f, points, n);
    return mp_const_none;
}

// outline_shape_part(color, points, from, to)
MOD_PAX_FN(outline_shape_part, 4, 4, 0) {
    size_t     n;
    pax_vec2f *points = mod_pax_get_points(args[1], 1, &n);
    pax_outline_shape_part(buf, mod_pax_get_col(args[0]), n, points, mp_obj_get_float(args[2]),
                           mp_obj_get_float(args[3]));
    m_del(pax_vec2f, points, n);
    return mp_const_none;
}

// outline_shape_cl(color, points, close)
MOD_PAX_FN(outline_shape_cl, 3, 3, 0) {
    size_t     n;
    pax_vec2f *points = mod_pax_get_points(args[1], 1, &n);
    pax_outline_shape_cl(buf, mod_pax_get_col(args[0]), n, points, mp_obj_is_true(args[2]));
    m_del(pax_vec2f, points, n);
    return mp_const_none;
}

// outline_shape_part_cl(color, points, close, from, to)
MOD_PAX_FN(outline_shape_part_cl, 5, 5, 0) {
    size_t     n;
    pax_vec2f *points = mod_pax_get_points(args[1], 1, &n);
    pax_outline_shape_part_cl(buf, mod_pax_get_col(args[0]), n, points, mp_obj_is_true(args[2]),
                              mp_obj_get_float(args[3]), mp_obj_get_float(args[4]));
    m_del(pax_vec2f, points, n);
    return mp_const_none;
}

// draw_shape(color, points): fills a (concave, not self-intersecting) polygon.
MOD_PAX_FN(draw_shape, 2, 2, 0) {
    size_t     n;
    pax_vec2f *points = mod_pax_get_points(args[1], 0, &n);
    pax_draw_shape(buf, mod_pax_get_col(args[0]), n, points);
    m_del(pax_vec2f, points, n);
    return mp_const_none;
}

// draw_shape_triang(color, points, triangles): triangles is a sequence of
// (i0, i1, i2) indices into points, e.g. from triang_concave(). PAX doesn't
// check the indices, so they're validated here.
MOD_PAX_FN(draw_shape_triang, 3, 3, 0) {
    size_t     n;
    pax_vec2f *points = mod_pax_get_points(args[1], 0, &n);
    size_t     n_tris;
    mp_obj_t  *tris_in;
    mp_obj_get_array(args[2], &n_tris, &tris_in);
    size_t *tris = m_new(size_t, n_tris * 3 + 1);
    for (size_t i = 0; i < n_tris; i++) {
        int tri[3];
        mod_pax_get_ints(tris_in[i], 3, tri);
        for (size_t j = 0; j < 3; j++) {
            if (tri[j] < 0 || (size_t)tri[j] >= n) {
                mp_raise_ValueError(MP_ERROR_TEXT("triangle index out of range"));
            }
            tris[i * 3 + j] = tri[j];
        }
    }
    pax_draw_shape_triang(buf, mod_pax_get_col(args[0]), n, points, n_tris, tris);
    m_del(size_t, tris, n_tris * 3 + 1);
    m_del(pax_vec2f, points, n);
    return mp_const_none;
}

/* ============ BUFFER: TEXT ============ */

// draw_text/center_text/right_text(color, font, size, x, y, text) -> (w, h)
// draw_text_adv(color, font, size, x, y, text, halign=ALIGN_BEGIN,
//               valign=ALIGN_BEGIN, cursorpos=-1) -> (w, h, cursor_x, cursor_y)
static mp_obj_t mod_pax_text_common(pax_buf_t *buf, size_t n_args, mp_obj_t const *args, pax_align_t halign, bool adv) {
    pax_col_t         col  = mod_pax_get_col(args[0]);
    pax_font_t const *font = mod_pax_get_font(args[1]);
    float             size = mp_obj_get_float(args[2]);
    float             x = mp_obj_get_float(args[3]), y = mp_obj_get_float(args[4]);
    size_t            len;
    char const       *text   = mp_obj_str_get_data(args[5], &len);
    pax_align_t       valign = PAX_ALIGN_BEGIN;
    ptrdiff_t         cursor = -1;
    if (n_args > 6) {
        halign = mod_pax_get_align(args[6]);
    }
    if (n_args > 7) {
        valign = mod_pax_get_align(args[7]);
    }
    if (n_args > 8) {
        cursor = mp_obj_get_int(args[8]);
    }
    pax_2vec2f dims = pax_draw_text_adv(buf, col, font, size, x, y, text, len, halign, valign, cursor);
    return mod_pax_new_floats(adv ? 4 : 2, &dims.x0);
}

MOD_PAX_FN(draw_text, 6, 6, 0) {
    return mod_pax_text_common(buf, n_args, args, PAX_ALIGN_BEGIN, false);
}

MOD_PAX_FN(center_text, 6, 6, 0) {
    return mod_pax_text_common(buf, n_args, args, PAX_ALIGN_CENTER, false);
}

MOD_PAX_FN(right_text, 6, 6, 0) {
    return mod_pax_text_common(buf, n_args, args, PAX_ALIGN_END, false);
}

MOD_PAX_FN(draw_text_adv, 6, 9, 0) {
    return mod_pax_text_common(buf, n_args, args, PAX_ALIGN_BEGIN, true);
}

/* ============ BUFFER: ORIENTATION ============ */

MOD_PAX_FN(orient_det_vec2f, 1, 1, 0) {
    return mod_pax_new_vec2f(pax_orient_det_vec2f(buf, mod_pax_get_vec2f(args[0])));
}

MOD_PAX_FN(unorient_det_vec2f, 1, 1, 0) {
    return mod_pax_new_vec2f(pax_unorient_det_vec2f(buf, mod_pax_get_vec2f(args[0])));
}

MOD_PAX_FN(orient_det_rectf, 1, 1, 0) {
    return mod_pax_new_rectf(pax_orient_det_rectf(buf, mod_pax_get_rectf(args[0])));
}

MOD_PAX_FN(unorient_det_rectf, 1, 1, 0) {
    return mod_pax_new_rectf(pax_unorient_det_rectf(buf, mod_pax_get_rectf(args[0])));
}

MOD_PAX_FN(orient_det_vec2i, 1, 1, 0) {
    return mod_pax_new_vec2i(pax_orient_det_vec2i(buf, mod_pax_get_vec2i(args[0])));
}

MOD_PAX_FN(unorient_det_vec2i, 1, 1, 0) {
    return mod_pax_new_vec2i(pax_unorient_det_vec2i(buf, mod_pax_get_vec2i(args[0])));
}

MOD_PAX_FN(orient_det_recti, 1, 1, 0) {
    return mod_pax_new_recti(pax_orient_det_recti(buf, mod_pax_get_recti(args[0])));
}

MOD_PAX_FN(unorient_det_recti, 1, 1, 0) {
    return mod_pax_new_recti(pax_unorient_det_recti(buf, mod_pax_get_recti(args[0])));
}

/* ============ pax.Buffer ============ */

static void *mod_pax_alloc_pixels(size_t size) {
    void *mem = NULL;
    // Keep the scarce internal RAM for small buffers (sprites, glyph caches).
    // 64-byte alignment matches what pax_buf_init() itself does, for DMA.
    if (size > 16384) {
        mem = heap_caps_aligned_calloc(64, 1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (mem == NULL) {
        mem = heap_caps_aligned_calloc(64, 1, size, MALLOC_CAP_8BIT);
    }
    return mem;
}

// Sets a grey ramp palette (black to white, at most 256 entries).
static void mod_pax_set_default_palette(pax_buf_t *buf) {
    size_t     n       = buf->type_info.bpp >= 8 ? 256 : ((size_t)1 << buf->type_info.bpp);
    pax_col_t *palette = malloc(n * sizeof(pax_col_t));
    if (palette == NULL) {
        mp_raise_msg(&mp_type_MemoryError, MP_ERROR_TEXT("out of memory for the palette"));
    }
    for (size_t i = 0; i < n; i++) {
        uint32_t v = (uint32_t)(i * 255 / (n - 1));
        palette[i] = 0xff000000 | (v << 16) | (v << 8) | v;
    }
    pax_buf_set_palette(buf, palette, n);
    free(palette);
}

static mp_obj_t mod_pax_buffer_new(mp_int_t width, mp_int_t height, pax_buf_type_t type, pax_col_t const *palette,
                                   size_t palette_len, bool reversed, pax_orientation_t orientation) {
    if (width <= 0 || height <= 0 || width > MOD_PAX_MAX_DIM || height > MOD_PAX_MAX_DIM) {
        mp_raise_ValueError(MP_ERROR_TEXT("invalid buffer dimensions"));
    }
    pax_buf_type_info_t info       = pax_buf_type_info(type);
    bool                is_palette = info.fmt_type == PAX_BUF_SUBTYPE_PALETTE;
    if (palette != NULL && !is_palette) {
        mp_raise_ValueError(MP_ERROR_TEXT("palette given for a non-palette buffer type"));
    }

    // Create the Python object first: if that fails, nothing has leaked yet.
    mod_pax_buffer_obj_t *self = mp_obj_malloc_with_finaliser(mod_pax_buffer_obj_t, &mod_pax_buffer_type);
    self->buf                  = NULL;
    self->res                  = NULL;

    size_t         size = ((size_t)info.bpp * width * height + 7) / 8;
    mod_pax_res_t *res  = calloc(1, sizeof(mod_pax_res_t));
    void          *mem  = res ? mod_pax_alloc_pixels((size + 63) & ~(size_t)63) : NULL;
    if (res != NULL && mem == NULL) {
        // Unreachable buffers only free their pixels when the GC runs, and
        // their pixels don't count towards the (small) GC heap, so the GC
        // may not have run yet. Collect and try once more.
        gc_collect();
        mem = mod_pax_alloc_pixels((size + 63) & ~(size_t)63);
    }
    if (mem == NULL) {
        free(res);
        mp_raise_msg_varg(&mp_type_MemoryError, MP_ERROR_TEXT("can't allocate %u bytes for the pixels"),
                          (unsigned)size);
    }
    // With our own memory, pax_buf_init() doesn't allocate and can't fail.
    pax_buf_init(&res->buf, mem, width, height, type);
    res->mem = mem;
    mod_pax_res_link(res, &self->base);
    self->buf = &res->buf;
    self->res = res;

    pax_buf_reversed(self->buf, reversed);
    pax_buf_set_orientation(self->buf, orientation);
    if (is_palette) {
        pax_set_err(PAX_OK);
        if (palette != NULL) {
            pax_buf_set_palette(self->buf, palette, palette_len);
        } else {
            mod_pax_set_default_palette(self->buf);
        }
        // On failure, the finaliser frees the half-made buffer.
        mod_pax_check_err();
    }
    return MP_OBJ_FROM_PTR(self);
}

// pax.Buffer(width, height, type=BUF_32_8888ARGB, *, palette=None,
//            reversed=False, orientation=O_UPRIGHT)
static mp_obj_t mod_pax_buffer_make_new(mp_obj_type_t const *type, size_t n_args, size_t n_kw,
                                        mp_obj_t const *all_args) {
    enum { ARG_width, ARG_height, ARG_type, ARG_palette, ARG_reversed, ARG_orientation };
    static mp_arg_t const allowed_args[] = {
        {MP_QSTR_width, MP_ARG_REQUIRED | MP_ARG_INT, {.u_int = 0}},
        {MP_QSTR_height, MP_ARG_REQUIRED | MP_ARG_INT, {.u_int = 0}},
        {MP_QSTR_type, MP_ARG_OBJ, {.u_rom_obj = MP_ROM_INT(PAX_BUF_32_8888ARGB)}},
        {MP_QSTR_palette, MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_rom_obj = MP_ROM_NONE}},
        {MP_QSTR_reversed, MP_ARG_KW_ONLY | MP_ARG_BOOL, {.u_bool = false}},
        {MP_QSTR_orientation, MP_ARG_KW_ONLY | MP_ARG_OBJ, {.u_rom_obj = MP_ROM_INT(PAX_O_UPRIGHT)}},
    };
    mp_arg_val_t args[MP_ARRAY_SIZE(allowed_args)];
    mp_arg_parse_all_kw_array(n_args, n_kw, all_args, MP_ARRAY_SIZE(allowed_args), allowed_args, args);

    pax_buf_type_t    buf_type    = mod_pax_get_buf_type(args[ARG_type].u_obj);
    pax_orientation_t orientation = mod_pax_get_orientation(args[ARG_orientation].u_obj);
    pax_col_t        *palette     = NULL;
    size_t            palette_len = 0;
    if (args[ARG_palette].u_obj != mp_const_none) {
        mp_obj_t *items;
        mp_obj_get_array(args[ARG_palette].u_obj, &palette_len, &items);
        if (palette_len == 0) {
            mp_raise_ValueError(MP_ERROR_TEXT("palette can't be empty"));
        }
        palette = m_new(pax_col_t, palette_len);
        for (size_t i = 0; i < palette_len; i++) {
            palette[i] = mod_pax_get_col(items[i]);
        }
    }
    return mod_pax_buffer_new(args[ARG_width].u_int, args[ARG_height].u_int, buf_type, palette, palette_len,
                              args[ARG_reversed].u_bool, orientation);
}

// Buffer.deinit(): frees the pixel memory. Any later use raises ValueError.
// Calling it again is harmless. On the display framebuffer object (from
// default_buffer()) it only detaches the object; the framebuffer stays.
static mp_obj_t mod_pax_buffer_deinit(mp_obj_t self_in) {
    mod_pax_buffer_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->res != NULL) {
        mod_pax_res_release(self->res);
    }
    self->buf = NULL;
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_buffer_deinit_obj, mod_pax_buffer_deinit);

static mp_obj_t mod_pax_buffer_exit(size_t n_args, mp_obj_t const *args) {
    (void)n_args;
    return mod_pax_buffer_deinit(args[0]);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_pax_buffer_exit_obj, 4, 4, mod_pax_buffer_exit);

static void mod_pax_buffer_print(mp_print_t const *print, mp_obj_t self_in, mp_print_kind_t kind) {
    (void)kind;
    mod_pax_buffer_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->buf == NULL) {
        mp_print_str(print, "<Buffer destroyed>");
        return;
    }
    mp_printf(print, "<Buffer %dx%d type=%d orientation=%d%s>", pax_buf_get_width(self->buf),
              pax_buf_get_height(self->buf), (int)pax_buf_get_type(self->buf), (int)pax_buf_get_orientation(self->buf),
              self->res ? "" : " display");
}

static mp_rom_map_elem_t const mod_pax_buffer_locals_table[] = {
    {MP_ROM_QSTR(MP_QSTR_deinit), MP_ROM_PTR(&mod_pax_buffer_deinit_obj)},
    {MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&mod_pax_buffer_deinit_obj)},
    {MP_ROM_QSTR(MP_QSTR___enter__), MP_ROM_PTR(&mp_identity_obj)},
    {MP_ROM_QSTR(MP_QSTR___exit__), MP_ROM_PTR(&mod_pax_buffer_exit_obj)},
#include "modpax_buffer_funcs.h"
};
static MP_DEFINE_CONST_DICT(mod_pax_buffer_locals, mod_pax_buffer_locals_table);

MP_DEFINE_CONST_OBJ_TYPE(
    mod_pax_buffer_type,
    MP_QSTR_Buffer,
    MP_TYPE_FLAG_NONE,
    make_new, mod_pax_buffer_make_new,
    print, mod_pax_buffer_print,
    locals_dict, &mod_pax_buffer_locals
    );

// default_buffer() -> Buffer: the display framebuffer as a Buffer object.
static mp_obj_t mod_pax_default_buffer(void) {
    pax_buf_t            *buf  = mod_pax_default();
    mod_pax_buffer_obj_t *self = mp_obj_malloc(mod_pax_buffer_obj_t, &mod_pax_buffer_type);
    self->buf                  = buf;
    self->res                  = NULL;
    return MP_OBJ_FROM_PTR(self);
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_pax_default_buffer_obj, mod_pax_default_buffer);

bool mod_pax_type_from_display_format(bsp_display_color_format_t format, pax_buf_type_t *type) {
    // Same mapping as main/main.c. The BSP and PAX enums happen to share the
    // order, but don't rely on it.
    static uint8_t const map[] = {
        [BSP_DISPLAY_COLOR_FORMAT_1_PAL]        = PAX_BUF_1_PAL,
        [BSP_DISPLAY_COLOR_FORMAT_2_PAL]        = PAX_BUF_2_PAL,
        [BSP_DISPLAY_COLOR_FORMAT_4_PAL]        = PAX_BUF_4_PAL,
        [BSP_DISPLAY_COLOR_FORMAT_8_PAL]        = PAX_BUF_8_PAL,
        [BSP_DISPLAY_COLOR_FORMAT_16_PAL]       = PAX_BUF_16_PAL,
        [BSP_DISPLAY_COLOR_FORMAT_1_GREY]       = PAX_BUF_1_GREY,
        [BSP_DISPLAY_COLOR_FORMAT_2_GREY]       = PAX_BUF_2_GREY,
        [BSP_DISPLAY_COLOR_FORMAT_4_GREY]       = PAX_BUF_4_GREY,
        [BSP_DISPLAY_COLOR_FORMAT_8_GREY]       = PAX_BUF_8_GREY,
        [BSP_DISPLAY_COLOR_FORMAT_8_332RGB]     = PAX_BUF_8_332RGB,
        [BSP_DISPLAY_COLOR_FORMAT_16_565RGB]    = PAX_BUF_16_565RGB,
        [BSP_DISPLAY_COLOR_FORMAT_4_1111ARGB]   = PAX_BUF_4_1111ARGB,
        [BSP_DISPLAY_COLOR_FORMAT_8_2222ARGB]   = PAX_BUF_8_2222ARGB,
        [BSP_DISPLAY_COLOR_FORMAT_16_4444ARGB]  = PAX_BUF_16_4444ARGB,
        [BSP_DISPLAY_COLOR_FORMAT_24_888RGB]    = PAX_BUF_24_888RGB,
        [BSP_DISPLAY_COLOR_FORMAT_32_8888ARGB]  = PAX_BUF_32_8888ARGB,
    };
    // BSP_DISPLAY_COLOR_FORMAT_18_666RGB (and anything newer) has no PAX type.
    if ((unsigned)format >= MP_ARRAY_SIZE(map)) {
        return false;
    }
    *type = (pax_buf_type_t)map[format];
    return true;
}

// display_buffer() -> Buffer: a new buffer that bsp.display_blit() accepts,
// set up like main.c's framebuffer (panel resolution, pixel format,
// endianness and default rotation), e.g. for double buffering. For palette
// displays it copies the display framebuffer's palette when there is one.
static mp_obj_t mod_pax_display_buffer(void) {
    size_t                     h_res, v_res;
    bsp_display_color_format_t format;
    bsp_display_endianness_t   endian;
    mod_bsp_check_esp_err(bsp_display_get_parameters(&h_res, &v_res, &format, &endian));
    pax_buf_type_t type;
    if (!mod_pax_type_from_display_format(format, &type)) {
        mp_raise_ValueError(MP_ERROR_TEXT("display color format not supported by PAX"));
    }
    pax_orientation_t orientation;
    switch (bsp_display_get_default_rotation()) {
        case BSP_DISPLAY_ROTATION_90: orientation = PAX_O_ROT_CCW; break;
        case BSP_DISPLAY_ROTATION_180: orientation = PAX_O_ROT_HALF; break;
        case BSP_DISPLAY_ROTATION_270: orientation = PAX_O_ROT_CW; break;
        default: orientation = PAX_O_UPRIGHT; break;
    }
    pax_col_t const *palette     = NULL;
    size_t           palette_len = 0;
    if (mod_pax_default_buf != NULL && mod_pax_default_buf->buf != NULL && mod_pax_default_buf->type == type) {
        palette = pax_buf_get_palette(mod_pax_default_buf, &palette_len);
        if (palette_len == 0) {
            palette = NULL;
        }
    }
    if (pax_buf_type_info(type).fmt_type != PAX_BUF_SUBTYPE_PALETTE) {
        palette = NULL;
    }
    return mod_pax_buffer_new(h_res, v_res, type, palette, palette_len, endian == BSP_DISPLAY_ENDIAN_BIG, orientation);
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_pax_display_buffer_obj, mod_pax_display_buffer);

/* ============ pax.Font ============ */

static void mod_pax_font_print(mp_print_t const *print, mp_obj_t self_in, mp_print_kind_t kind) {
    (void)kind;
    mod_pax_font_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->font == NULL) {
        mp_print_str(print, "<Font freed>");
    } else {
        mp_printf(print, "<Font '%s'>", self->font->name ? self->font->name : "");
    }
}

// Attributes: name, default_size, recommend_aa.
static void mod_pax_font_attr(mp_obj_t self_in, qstr attr, mp_obj_t *dest) {
    mod_pax_font_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (dest[0] != MP_OBJ_NULL) {
        return;  // Attributes are read-only.
    }
    if (attr != MP_QSTR_name && attr != MP_QSTR_default_size && attr != MP_QSTR_recommend_aa) {
        // Not one of ours: continue the lookup in locals_dict (__del__).
        dest[1] = MP_OBJ_SENTINEL;
        return;
    }
    if (self->font == NULL) {
        mp_raise_ValueError(MP_ERROR_TEXT("pax.Font has been freed"));
    }
    if (attr == MP_QSTR_name) {
        char const *name = self->font->name ? self->font->name : "";
        dest[0]          = mp_obj_new_str(name, strlen(name));
    } else if (attr == MP_QSTR_default_size) {
        dest[0] = MP_OBJ_NEW_SMALL_INT(self->font->default_size);
    } else {
        dest[0] = mp_obj_new_bool(self->font->recommend_aa);
    }
}

static mp_obj_t mod_pax_font_del(mp_obj_t self_in) {
    mod_pax_font_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->res != NULL) {
        mod_pax_res_release(self->res);
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_font_del_obj, mod_pax_font_del);

static mp_rom_map_elem_t const mod_pax_font_locals_table[] = {
    {MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&mod_pax_font_del_obj)},
};
static MP_DEFINE_CONST_DICT(mod_pax_font_locals, mod_pax_font_locals_table);

MP_DEFINE_CONST_OBJ_TYPE(
    mod_pax_font_type,
    MP_QSTR_Font,
    MP_TYPE_FLAG_NONE,
    print, mod_pax_font_print,
    attr, mod_pax_font_attr,
    locals_dict, &mod_pax_font_locals
    );

static mod_pax_font_obj_t const mod_pax_font_sky_obj             = {{&mod_pax_font_type}, &pax_font_sky_raw, NULL};
static mod_pax_font_obj_t const mod_pax_font_sky_mono_obj        = {{&mod_pax_font_type}, &pax_font_sky_mono_raw, NULL};
static mod_pax_font_obj_t const mod_pax_font_marker_obj          = {{&mod_pax_font_type}, &pax_font_marker_raw, NULL};
static mod_pax_font_obj_t const mod_pax_font_saira_condensed_obj = {
    {&mod_pax_font_type}, &pax_font_saira_condensed_raw, NULL};
static mod_pax_font_obj_t const mod_pax_font_saira_regular_obj = {
    {&mod_pax_font_type}, &pax_font_saira_regular_raw, NULL};

static mod_pax_font_obj_t const *const mod_pax_builtin_fonts[] = {
    &mod_pax_font_sky_obj,
    &mod_pax_font_sky_mono_obj,
    &mod_pax_font_marker_obj,
    &mod_pax_font_saira_condensed_obj,
    &mod_pax_font_saira_regular_obj,
};

static mp_rom_obj_tuple_t const mod_pax_fonts_tuple = {
    {&mp_type_tuple},
    5,
    {
        MP_ROM_PTR(&mod_pax_font_sky_obj),
        MP_ROM_PTR(&mod_pax_font_sky_mono_obj),
        MP_ROM_PTR(&mod_pax_font_marker_obj),
        MP_ROM_PTR(&mod_pax_font_saira_condensed_obj),
        MP_ROM_PTR(&mod_pax_font_saira_regular_obj),
    },
};

// get_font(name) -> Font or None: finds a built-in font by name (case
// insensitive), like pax_get_font(). (pax_get_font() itself searches
// pax_fonts_index, which is empty in this build.)
static mp_obj_t mod_pax_get_font_fn(mp_obj_t name_in) {
    char const *name = mp_obj_str_get_str(name_in);
    for (size_t i = 0; i < MP_ARRAY_SIZE(mod_pax_builtin_fonts); i++) {
        if (strcasecmp(mod_pax_builtin_fonts[i]->font->name, name) == 0) {
            return MP_OBJ_FROM_PTR(mod_pax_builtin_fonts[i]);
        }
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_get_font_obj, mod_pax_get_font_fn);

// pax_load_font() (PAX 2.2.2) never sets font->name, leaving it pointing
// at uninitialised memory (so reading it, or storing the font again, could
// read anything). Its single allocation does reserve n_name + 1 bytes for
// the name at the very end, and the file ends with the NUL-terminated name,
// so read the header counts and the name ourselves. Falls back to "".
static void mod_pax_fix_font_name(pax_font_t *font, FILE *fd) {
    font->name = "";
    // Header: "pax_font_t\0", u16 version, then u64 n_bmpv, n_bitmap,
    // n_name and n_ranges, all little-endian.
    uint8_t hdr[11 + 2 + 4 * 8];
    if (fseek(fd, 0, SEEK_SET) != 0 || fread(hdr, 1, sizeof(hdr), fd) != sizeof(hdr)) {
        return;
    }
    uint64_t v[4] = {0, 0, 0, 0};
    for (size_t k = 0; k < 4; k++) {
        for (size_t i = 0; i < 8; i++) {
            v[k] |= (uint64_t)hdr[13 + 8 * k + i] << (8 * i);
        }
    }
    size_t n_bmpv = v[0], n_bitmap = v[1], n_name = v[2], n_ranges = v[3];
    if (n_name > 255) {
        return;
    }
    // Same size computation as pax_load_font(), which already succeeded with
    // these values, so this is the size of the font's allocation.
    size_t required = sizeof(pax_font_t) + n_ranges * sizeof(pax_font_range_t) + n_bmpv * sizeof(pax_bmpv_t) +
                      n_bitmap + n_name + 1;
    char *name = (char *)font + required - n_name - 1;
    if (fseek(fd, -(long)(n_name + 1), SEEK_END) != 0 || fread(name, 1, n_name + 1, fd) != n_name + 1) {
        return;
    }
    name[n_name] = 0;
    font->name   = name;
}

// load_font(path) -> Font: loads a .pax_font file (pax_load_font()). The
// font lives outside the GC heap and is freed with the Font object. Note
// that PAX trusts the file's contents, so only load fonts you trust.
static mp_obj_t mod_pax_load_font(mp_obj_t path_in) {
    char const *path = mp_obj_str_get_str(path_in);
    // Allocate the object first so nothing can leak once the font exists.
    mod_pax_font_obj_t *self = mp_obj_malloc_with_finaliser(mod_pax_font_obj_t, &mod_pax_font_type);
    self->font               = NULL;
    self->res                = NULL;
    mod_pax_res_t *res       = calloc(1, sizeof(mod_pax_res_t));
    if (res == NULL) {
        mp_raise_msg(&mp_type_MemoryError, MP_ERROR_TEXT("out of memory"));
    }
    FILE *fd = fopen(path, "rb");
    if (fd == NULL) {
        int err = errno;
        free(res);
        mp_raise_OSError(err);
    }
    pax_set_err(PAX_OK);
    pax_font_t *font = pax_load_font(fd);
    if (font != NULL) {
        mod_pax_fix_font_name(font, fd);
    }
    fclose(fd);
    if (font == NULL) {
        free(res);
        mod_pax_check_err();
        mp_raise_msg(&mp_type_PaxError, MP_ERROR_TEXT("failed to load font"));
    }
    res->mem = font;
    mod_pax_res_link(res, &self->base);
    self->font = font;
    self->res  = res;
    return MP_OBJ_FROM_PTR(self);
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_load_font_obj, mod_pax_load_font);

// store_font(path, font): writes a font to a .pax_font file (pax_store_font()).
static mp_obj_t mod_pax_store_font(mp_obj_t path_in, mp_obj_t font_in) {
    pax_font_t const *font = mod_pax_get_font(font_in);
    FILE             *fd   = fopen(mp_obj_str_get_str(path_in), "wb");
    if (fd == NULL) {
        mp_raise_OSError(errno);
    }
    pax_set_err(PAX_OK);
    pax_store_font(fd, font);
    fclose(fd);
    mod_pax_check_err();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_store_font_obj, mod_pax_store_font);

// text_size(font, size, text) -> (w, h)
static mp_obj_t mod_pax_text_size(mp_obj_t font_in, mp_obj_t size_in, mp_obj_t text_in) {
    size_t      len;
    char const *text = mp_obj_str_get_data(text_in, &len);
    pax_set_err(PAX_OK);
    pax_2vec2f dims = pax_text_size_adv(mod_pax_get_font(font_in), mp_obj_get_float(size_in), text, len,
                                        PAX_ALIGN_BEGIN, PAX_ALIGN_BEGIN, -1);
    mod_pax_check_err();
    return mod_pax_new_floats(2, &dims.x0);
}
static MP_DEFINE_CONST_FUN_OBJ_3(mod_pax_text_size_obj, mod_pax_text_size);

// text_size_adv(font, size, text, halign=ALIGN_BEGIN, valign=ALIGN_BEGIN,
//               cursorpos=-1) -> (w, h, cursor_x, cursor_y)
static mp_obj_t mod_pax_text_size_adv(size_t n_args, mp_obj_t const *args) {
    size_t      len;
    char const *text   = mp_obj_str_get_data(args[2], &len);
    pax_align_t halign = n_args > 3 ? mod_pax_get_align(args[3]) : PAX_ALIGN_BEGIN;
    pax_align_t valign = n_args > 4 ? mod_pax_get_align(args[4]) : PAX_ALIGN_BEGIN;
    ptrdiff_t   cursor = n_args > 5 ? mp_obj_get_int(args[5]) : -1;
    pax_set_err(PAX_OK);
    pax_2vec2f dims
        = pax_text_size_adv(mod_pax_get_font(args[0]), mp_obj_get_float(args[1]), text, len, halign, valign, cursor);
    mod_pax_check_err();
    return mod_pax_new_floats(4, &dims.x0);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_pax_text_size_adv_obj, 3, 6, mod_pax_text_size_adv);

/* ============ pax.Shader ============ */

// shader_texture(texture, interpolate=True) -> Shader: PAX_SHADER_TEXTURE.
// shader_texture_op(texture, interpolate=True) -> Shader: PAX_SHADER_TEXTURE_OP
// (promises the texture is opaque, which is faster).
// interpolate=False uses pax_shader_texture (nearest neighbour) instead of
// pax_shader_texture_aa. Shaders are used with the shade_* functions; a
// bare Buffer works there too and means shader_texture(buf).
static mp_obj_t mod_pax_shader_new(size_t n_args, mp_obj_t const *args, bool opaque) {
    mod_pax_buffer_get(args[0]);
    mod_pax_shader_obj_t *self = mp_obj_malloc(mod_pax_shader_obj_t, &mod_pax_shader_type);
    self->texture              = args[0];
    self->opaque               = opaque;
    self->interpolate          = n_args < 2 || mp_obj_is_true(args[1]);
    return MP_OBJ_FROM_PTR(self);
}

static mp_obj_t mod_pax_shader_texture(size_t n_args, mp_obj_t const *args) {
    return mod_pax_shader_new(n_args, args, false);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_pax_shader_texture_obj, 1, 2, mod_pax_shader_texture);

static mp_obj_t mod_pax_shader_texture_op(size_t n_args, mp_obj_t const *args) {
    return mod_pax_shader_new(n_args, args, true);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_pax_shader_texture_op_obj, 1, 2, mod_pax_shader_texture_op);

MP_DEFINE_CONST_OBJ_TYPE(
    mod_pax_shader_type,
    MP_QSTR_Shader,
    MP_TYPE_FLAG_NONE
    );

/* ============ DEBUG AND RENDERER ============ */

static mp_obj_t mod_pax_get_err(void) {
    return MP_OBJ_NEW_SMALL_INT(pax_get_err());
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_pax_get_err_obj, mod_pax_get_err);

static mp_obj_t mod_pax_desc_err(mp_obj_t err_in) {
    char const *desc = pax_desc_err(mp_obj_get_int(err_in));
    return mp_obj_new_str(desc, strlen(desc));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_desc_err_obj, mod_pax_desc_err);

static mp_obj_t mod_pax_join(void) {
    pax_join();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_pax_join_obj, mod_pax_join);

// buf_type_info(type) -> (bpp, a, r, g, b, fmt_type)
static mp_obj_t mod_pax_buf_type_info(mp_obj_t type_in) {
    pax_buf_type_info_t info = pax_buf_type_info(mod_pax_get_buf_type(type_in));
    int values[6] = {info.bpp, info.a, info.r, info.g, info.b, info.fmt_type};
    return mod_pax_new_ints(6, values);
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_buf_type_info_obj, mod_pax_buf_type_info);

static mp_obj_t mod_pax_buf_calc_size_dynamic(mp_obj_t w_in, mp_obj_t h_in, mp_obj_t type_in) {
    pax_buf_type_info_t info = pax_buf_type_info(mod_pax_get_buf_type(type_in));
    mp_int_t            w = mp_obj_get_int(w_in), h = mp_obj_get_int(h_in);
    if (w < 0 || h < 0) {
        mp_raise_ValueError(MP_ERROR_TEXT("negative dimensions"));
    }
    return mp_obj_new_int_from_ull(((unsigned long long)info.bpp * w * h + 7) / 8);
}
static MP_DEFINE_CONST_FUN_OBJ_3(mod_pax_buf_calc_size_dynamic_obj, mod_pax_buf_calc_size_dynamic);

/* ============ COLORS ============ */

static mp_obj_t mod_pax_col_rgb(mp_obj_t r, mp_obj_t g, mp_obj_t b) {
    return mod_pax_new_col(pax_col_rgb(mp_obj_get_int(r), mp_obj_get_int(g), mp_obj_get_int(b)));
}
static MP_DEFINE_CONST_FUN_OBJ_3(mod_pax_col_rgb_obj, mod_pax_col_rgb);

static mp_obj_t mod_pax_col_argb(size_t n_args, mp_obj_t const *args) {
    (void)n_args;
    return mod_pax_new_col(pax_col_argb(mp_obj_get_int(args[0]), mp_obj_get_int(args[1]), mp_obj_get_int(args[2]),
                                        mp_obj_get_int(args[3])));
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_pax_col_argb_obj, 4, 4, mod_pax_col_argb);

static mp_obj_t mod_pax_col_hsv(mp_obj_t h, mp_obj_t s, mp_obj_t v) {
    return mod_pax_new_col(pax_col_hsv(mp_obj_get_int(h), mp_obj_get_int(s), mp_obj_get_int(v)));
}
static MP_DEFINE_CONST_FUN_OBJ_3(mod_pax_col_hsv_obj, mod_pax_col_hsv);

static mp_obj_t mod_pax_col_ahsv(size_t n_args, mp_obj_t const *args) {
    (void)n_args;
    return mod_pax_new_col(pax_col_ahsv(mp_obj_get_int(args[0]), mp_obj_get_int(args[1]), mp_obj_get_int(args[2]),
                                        mp_obj_get_int(args[3])));
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_pax_col_ahsv_obj, 4, 4, mod_pax_col_ahsv);

static mp_obj_t mod_pax_col_hsv_alt(mp_obj_t h, mp_obj_t s, mp_obj_t v) {
    return mod_pax_new_col(pax_col_hsv_alt(mp_obj_get_int(h), mp_obj_get_int(s), mp_obj_get_int(v)));
}
static MP_DEFINE_CONST_FUN_OBJ_3(mod_pax_col_hsv_alt_obj, mod_pax_col_hsv_alt);

static mp_obj_t mod_pax_col_ahsv_alt(size_t n_args, mp_obj_t const *args) {
    (void)n_args;
    return mod_pax_new_col(pax_col_ahsv_alt(mp_obj_get_int(args[0]), mp_obj_get_int(args[1]), mp_obj_get_int(args[2]),
                                            mp_obj_get_int(args[3])));
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_pax_col_ahsv_alt_obj, 4, 4, mod_pax_col_ahsv_alt);

// undo_ahsv(col) -> (a, h, s, v)
static mp_obj_t mod_pax_undo_ahsv(mp_obj_t col) {
    uint8_t a, h, s, v;
    pax_undo_ahsv(mod_pax_get_col(col), &a, &h, &s, &v);
    int values[4] = {a, h, s, v};
    return mod_pax_new_ints(4, values);
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_undo_ahsv_obj, mod_pax_undo_ahsv);

// undo_hsv(col) -> (h, s, v)
static mp_obj_t mod_pax_undo_hsv(mp_obj_t col) {
    uint8_t h, s, v;
    pax_undo_hsv(mod_pax_get_col(col), &h, &s, &v);
    int values[3] = {h, s, v};
    return mod_pax_new_ints(3, values);
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_undo_hsv_obj, mod_pax_undo_hsv);

// undo_ahsv_alt(col) -> (a, h, s, v)
static mp_obj_t mod_pax_undo_ahsv_alt(mp_obj_t col) {
    uint8_t  a, s, v;
    uint16_t h;
    pax_undo_ahsv_alt(mod_pax_get_col(col), &a, &h, &s, &v);
    int values[4] = {a, h, s, v};
    return mod_pax_new_ints(4, values);
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_undo_ahsv_alt_obj, mod_pax_undo_ahsv_alt);

// undo_hsv_alt(col) -> (h, s, v)
static mp_obj_t mod_pax_undo_hsv_alt(mp_obj_t col) {
    uint8_t  s, v;
    uint16_t h;
    pax_undo_hsv_alt(mod_pax_get_col(col), &h, &s, &v);
    int values[3] = {h, s, v};
    return mod_pax_new_ints(3, values);
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_undo_hsv_alt_obj, mod_pax_undo_hsv_alt);

static mp_obj_t mod_pax_col_lerp(mp_obj_t part, mp_obj_t from, mp_obj_t to) {
    return mod_pax_new_col(pax_col_lerp(mp_obj_get_int(part), mod_pax_get_col(from), mod_pax_get_col(to)));
}
static MP_DEFINE_CONST_FUN_OBJ_3(mod_pax_col_lerp_obj, mod_pax_col_lerp);

static mp_obj_t mod_pax_col_merge(mp_obj_t base, mp_obj_t top) {
    return mod_pax_new_col(pax_col_merge(mod_pax_get_col(base), mod_pax_get_col(top)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_col_merge_obj, mod_pax_col_merge);

static mp_obj_t mod_pax_col_tint(mp_obj_t col, mp_obj_t tint) {
    return mod_pax_new_col(pax_col_tint(mod_pax_get_col(col), mod_pax_get_col(tint)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_col_tint_obj, mod_pax_col_tint);

static mp_obj_t mod_pax_col_reduce_alpha(mp_obj_t col, mp_obj_t coeff) {
    return mod_pax_new_col(pax_col_reduce_alpha(mod_pax_get_col(col), mp_obj_get_float(coeff)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_col_reduce_alpha_obj, mod_pax_col_reduce_alpha);

// closest_in_palette(palette, color) -> index
static mp_obj_t mod_pax_closest_in_palette(mp_obj_t palette_in, mp_obj_t col) {
    size_t    n;
    mp_obj_t *items;
    mp_obj_get_array(palette_in, &n, &items);
    pax_col_t *palette = m_new(pax_col_t, n ? n : 1);
    for (size_t i = 0; i < n; i++) {
        palette[i] = mod_pax_get_col(items[i]);
    }
    size_t index = pax_closest_in_palette(palette, n, mod_pax_get_col(col));
    m_del(pax_col_t, palette, n ? n : 1);
    return mp_obj_new_int_from_uint(index);
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_closest_in_palette_obj, mod_pax_closest_in_palette);

/* ============ MATRICES AND VECTORS ============ */

static mp_obj_t mod_pax_matrix_2d_identity(void) {
    return mod_pax_new_matrix(matrix_2d_identity());
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_pax_matrix_2d_identity_obj, mod_pax_matrix_2d_identity);

static mp_obj_t mod_pax_matrix_2d_scale(mp_obj_t x, mp_obj_t y) {
    return mod_pax_new_matrix(matrix_2d_scale(mp_obj_get_float(x), mp_obj_get_float(y)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_matrix_2d_scale_obj, mod_pax_matrix_2d_scale);

static mp_obj_t mod_pax_matrix_2d_translate(mp_obj_t x, mp_obj_t y) {
    return mod_pax_new_matrix(matrix_2d_translate(mp_obj_get_float(x), mp_obj_get_float(y)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_matrix_2d_translate_obj, mod_pax_matrix_2d_translate);

static mp_obj_t mod_pax_matrix_2d_shear(mp_obj_t x, mp_obj_t y) {
    return mod_pax_new_matrix(matrix_2d_shear(mp_obj_get_float(x), mp_obj_get_float(y)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_matrix_2d_shear_obj, mod_pax_matrix_2d_shear);

static mp_obj_t mod_pax_matrix_2d_rotate(mp_obj_t angle) {
    return mod_pax_new_matrix(matrix_2d_rotate(mp_obj_get_float(angle)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_matrix_2d_rotate_obj, mod_pax_matrix_2d_rotate);

static mp_obj_t mod_pax_matrix_2d_multiply(mp_obj_t a, mp_obj_t b) {
    return mod_pax_new_matrix(matrix_2d_multiply(mod_pax_get_matrix(a), mod_pax_get_matrix(b)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_matrix_2d_multiply_obj, mod_pax_matrix_2d_multiply);

// matrix_2d_transform(matrix, x, y) -> (x, y)
static mp_obj_t mod_pax_matrix_2d_transform(mp_obj_t m, mp_obj_t x_in, mp_obj_t y_in) {
    float xy[2] = {mp_obj_get_float(x_in), mp_obj_get_float(y_in)};
    matrix_2d_transform(mod_pax_get_matrix(m), &xy[0], &xy[1]);
    return mod_pax_new_floats(2, xy);
}
static MP_DEFINE_CONST_FUN_OBJ_3(mod_pax_matrix_2d_transform_obj, mod_pax_matrix_2d_transform);

// matrix_2d_transform_alt(matrix, (x, y)) -> (x, y)
static mp_obj_t mod_pax_matrix_2d_transform_alt(mp_obj_t m, mp_obj_t vec) {
    return mod_pax_new_vec2f(matrix_2d_transform_alt(mod_pax_get_matrix(m), mod_pax_get_vec2f(vec)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_matrix_2d_transform_alt_obj, mod_pax_matrix_2d_transform_alt);

static mp_obj_t mod_pax_matrix_2d_is_identity(mp_obj_t m) {
    return mp_obj_new_bool(matrix_2d_is_identity(mod_pax_get_matrix(m)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_matrix_2d_is_identity_obj, mod_pax_matrix_2d_is_identity);

static mp_obj_t mod_pax_matrix_2d_is_identity1(mp_obj_t m) {
    return mp_obj_new_bool(matrix_2d_is_identity1(mod_pax_get_matrix(m)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_matrix_2d_is_identity1_obj, mod_pax_matrix_2d_is_identity1);

static mp_obj_t mod_pax_matrix_2d_is_identity2(mp_obj_t m) {
    return mp_obj_new_bool(matrix_2d_is_identity2(mod_pax_get_matrix(m)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_matrix_2d_is_identity2_obj, mod_pax_matrix_2d_is_identity2);

static mp_obj_t mod_pax_recti_abs(mp_obj_t r) {
    return mod_pax_new_recti(pax_recti_abs(mod_pax_get_recti(r)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_recti_abs_obj, mod_pax_recti_abs);

static mp_obj_t mod_pax_rectf_abs(mp_obj_t r) {
    return mod_pax_new_rectf(pax_rectf_abs(mod_pax_get_rectf(r)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_rectf_abs_obj, mod_pax_rectf_abs);

static mp_obj_t mod_pax_recti_intersect(mp_obj_t a, mp_obj_t b) {
    return mod_pax_new_recti(pax_recti_intersect(mod_pax_get_recti(a), mod_pax_get_recti(b)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_recti_intersect_obj, mod_pax_recti_intersect);

static mp_obj_t mod_pax_rectf_intersect(mp_obj_t a, mp_obj_t b) {
    return mod_pax_new_rectf(pax_rectf_intersect(mod_pax_get_rectf(a), mod_pax_get_rectf(b)));
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_rectf_intersect_obj, mod_pax_rectf_intersect);

static mp_obj_t mod_pax_vec2f_unify(mp_obj_t v) {
    return mod_pax_new_vec2f(pax_vec2f_unify(mod_pax_get_vec2f(v)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_vec2f_unify_obj, mod_pax_vec2f_unify);

/* ============ ORIENTATION HELPERS ============ */

static mp_obj_t mod_pax_orient_flip_h(mp_obj_t o) {
    return MP_OBJ_NEW_SMALL_INT(pax_orient_flip_h(mod_pax_get_orientation(o)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_orient_flip_h_obj, mod_pax_orient_flip_h);

static mp_obj_t mod_pax_orient_flip_v(mp_obj_t o) {
    return MP_OBJ_NEW_SMALL_INT(pax_orient_flip_v(mod_pax_get_orientation(o)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_orient_flip_v_obj, mod_pax_orient_flip_v);

static mp_obj_t mod_pax_orient_rot_ccw(mp_obj_t o) {
    return MP_OBJ_NEW_SMALL_INT(pax_orient_rot_ccw(mod_pax_get_orientation(o)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_orient_rot_ccw_obj, mod_pax_orient_rot_ccw);

static mp_obj_t mod_pax_orient_rot_cw(mp_obj_t o) {
    return MP_OBJ_NEW_SMALL_INT(pax_orient_rot_cw(mod_pax_get_orientation(o)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_orient_rot_cw_obj, mod_pax_orient_rot_cw);

static mp_obj_t mod_pax_orient_rot_half(mp_obj_t o) {
    return MP_OBJ_NEW_SMALL_INT(pax_orient_rot_half(mod_pax_get_orientation(o)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_orient_rot_half_obj, mod_pax_orient_rot_half);

static mp_obj_t mod_pax_orient_inverse(mp_obj_t o) {
    return MP_OBJ_NEW_SMALL_INT(pax_orient_inverse(mod_pax_get_orientation(o)));
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_orient_inverse_obj, mod_pax_orient_inverse);

/* ============ VECTORISING AND TRIANGULATION ============ */

static size_t mod_pax_get_num_points(mp_obj_t obj, size_t min) {
    mp_int_t n = mp_obj_get_int(obj);
    if (n < (mp_int_t)min || n > 65536) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("num_points must be %d..65536"), (int)min);
    }
    return n;
}

// Reads 4 (x, y) control points, given as one sequence of 8 numbers or 4 pairs.
static pax_4vec2f mod_pax_get_bezier(mp_obj_t seq) {
    pax_4vec2f ctl;
    size_t     n;
    mp_obj_t  *items;
    mp_obj_get_array(seq, &n, &items);
    if (n == 4) {
        for (size_t i = 0; i < 4; i++) {
            pax_vec2f v          = mod_pax_get_vec2f(items[i]);
            (&ctl.x0)[2 * i]     = v.x;
            (&ctl.x0)[2 * i + 1] = v.y;
        }
    } else {
        mod_pax_get_floats(seq, 8, &ctl.x0);
    }
    return ctl;
}

static mp_obj_t mod_pax_vectorise_result(pax_vec2f *points, size_t n) {
    mp_obj_t ret = MP_OBJ_NULL;
    if (pax_get_err() == PAX_OK) {
        ret = mod_pax_new_points(n, points);
    }
    m_del(pax_vec2f, points, n);
    mod_pax_check_err();
    return ret;
}

// vectorise_bezier(num_points, control_points) -> [(x, y), ...]
static mp_obj_t mod_pax_vectorise_bezier(mp_obj_t n_in, mp_obj_t ctl_in) {
    size_t     n      = mod_pax_get_num_points(n_in, 4);
    pax_4vec2f ctl    = mod_pax_get_bezier(ctl_in);
    pax_vec2f *points = m_new(pax_vec2f, n);
    pax_set_err(PAX_OK);
    pax_vectorise_bezier(points, n, ctl);
    return mod_pax_vectorise_result(points, n);
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_vectorise_bezier_obj, mod_pax_vectorise_bezier);

// vectorise_bezier_part(num_points, control_points, from, to) -> [(x, y), ...]
static mp_obj_t mod_pax_vectorise_bezier_part(size_t n_args, mp_obj_t const *args) {
    (void)n_args;
    size_t     n      = mod_pax_get_num_points(args[0], 4);
    pax_4vec2f ctl    = mod_pax_get_bezier(args[1]);
    float      from   = mp_obj_get_float(args[2]);
    float      to     = mp_obj_get_float(args[3]);
    pax_vec2f *points = m_new(pax_vec2f, n);
    pax_set_err(PAX_OK);
    pax_vectorise_bezier_part(points, n, ctl, from, to);
    return mod_pax_vectorise_result(points, n);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_pax_vectorise_bezier_part_obj, 4, 4, mod_pax_vectorise_bezier_part);

// vectorise_circle(num_points, x, y, r) -> [(x, y), ...]
static mp_obj_t mod_pax_vectorise_circle(size_t n_args, mp_obj_t const *args) {
    (void)n_args;
    size_t     n      = mod_pax_get_num_points(args[0], 2);
    float      x      = mp_obj_get_float(args[1]);
    float      y      = mp_obj_get_float(args[2]);
    float      r      = mp_obj_get_float(args[3]);
    pax_vec2f *points = m_new(pax_vec2f, n);
    pax_set_err(PAX_OK);
    pax_vectorise_circle(points, n, x, y, r);
    return mod_pax_vectorise_result(points, n);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_pax_vectorise_circle_obj, 4, 4, mod_pax_vectorise_circle);

// vectorise_arc(num_points, x, y, r, a0, a1) -> [(x, y), ...]
static mp_obj_t mod_pax_vectorise_arc(size_t n_args, mp_obj_t const *args) {
    (void)n_args;
    size_t n = mod_pax_get_num_points(args[0], 2);
    float  f[5];
    for (size_t i = 0; i < 5; i++) {
        f[i] = mp_obj_get_float(args[1 + i]);
    }
    pax_vec2f *points = m_new(pax_vec2f, n);
    pax_set_err(PAX_OK);
    pax_vectorise_arc(points, n, f[0], f[1], f[2], f[3], f[4]);
    return mod_pax_vectorise_result(points, n);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_pax_vectorise_arc_obj, 6, 6, mod_pax_vectorise_arc);

// transform_shape(points, matrix) -> new list of points
static mp_obj_t mod_pax_transform_shape(mp_obj_t points_in, mp_obj_t matrix_in) {
    matrix_2d_t m = mod_pax_get_matrix(matrix_in);
    size_t      n;
    pax_vec2f  *points = mod_pax_get_points(points_in, 0, &n);
    pax_transform_shape(n, points, m);
    mp_obj_t ret = mod_pax_new_points(n, points);
    m_del(pax_vec2f, points, n);
    return ret;
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_pax_transform_shape_obj, mod_pax_transform_shape);

// triang_concave(points) -> [(i0, i1, i2), ...] (empty if it failed)
static mp_obj_t mod_pax_triang_concave(mp_obj_t points_in) {
    size_t     n;
    pax_vec2f *points = mod_pax_get_points(points_in, 0, &n);
    size_t    *tris   = NULL;
    pax_set_err(PAX_OK);
    size_t n_tris = pax_triang_concave(&tris, n, points);
    m_del(pax_vec2f, points, n);
    if (tris == NULL) {
        n_tris = 0;
    }
    // Copy to the GC heap before building the list, so that tris (malloc'd
    // by PAX) can't leak if allocating the list raises.
    int *copy = NULL;
    if (n_tris > 0) {
        copy = malloc(n_tris * 3 * sizeof(int));
        if (copy != NULL) {
            for (size_t i = 0; i < n_tris * 3; i++) {
                copy[i] = (int)tris[i];
            }
        }
    }
    free(tris);
    if (n_tris > 0 && copy == NULL) {
        mp_raise_msg(&mp_type_MemoryError, MP_ERROR_TEXT("out of memory"));
    }
    mp_obj_t list = mp_obj_new_list(0, NULL);
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        for (size_t i = 0; i < n_tris; i++) {
            mp_obj_list_append(list, mod_pax_new_ints(3, &copy[i * 3]));
        }
        nlr_pop();
    } else {
        free(copy);
        nlr_jump(nlr.ret_val);
    }
    free(copy);
    return list;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_pax_triang_concave_obj, mod_pax_triang_concave);

/* ============ MODULE ============ */

static mp_rom_map_elem_t const mp_module_pax_globals_table[] = {
    {MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_pax)},

    // Types.
    {MP_ROM_QSTR(MP_QSTR_Buffer), MP_ROM_PTR(&mod_pax_buffer_type)},
    {MP_ROM_QSTR(MP_QSTR_Font), MP_ROM_PTR(&mod_pax_font_type)},
    {MP_ROM_QSTR(MP_QSTR_Shader), MP_ROM_PTR(&mod_pax_shader_type)},
    {MP_ROM_QSTR(MP_QSTR_PaxError), MP_ROM_PTR(&mp_type_PaxError)},

    // Buffers.
    {MP_ROM_QSTR(MP_QSTR_default_buffer), MP_ROM_PTR(&mod_pax_default_buffer_obj)},
    {MP_ROM_QSTR(MP_QSTR_display_buffer), MP_ROM_PTR(&mod_pax_display_buffer_obj)},
    {MP_ROM_QSTR(MP_QSTR_buf_type_info), MP_ROM_PTR(&mod_pax_buf_type_info_obj)},
    {MP_ROM_QSTR(MP_QSTR_buf_calc_size_dynamic), MP_ROM_PTR(&mod_pax_buf_calc_size_dynamic_obj)},

    // Everything that takes an optional target buffer (also Buffer methods).
#include "modpax_buffer_funcs.h"

    // Debug and renderer.
    {MP_ROM_QSTR(MP_QSTR_get_err), MP_ROM_PTR(&mod_pax_get_err_obj)},
    {MP_ROM_QSTR(MP_QSTR_desc_err), MP_ROM_PTR(&mod_pax_desc_err_obj)},
    {MP_ROM_QSTR(MP_QSTR_join), MP_ROM_PTR(&mod_pax_join_obj)},

    // Colors.
    {MP_ROM_QSTR(MP_QSTR_col_rgb), MP_ROM_PTR(&mod_pax_col_rgb_obj)},
    {MP_ROM_QSTR(MP_QSTR_col_argb), MP_ROM_PTR(&mod_pax_col_argb_obj)},
    {MP_ROM_QSTR(MP_QSTR_col_hsv), MP_ROM_PTR(&mod_pax_col_hsv_obj)},
    {MP_ROM_QSTR(MP_QSTR_col_ahsv), MP_ROM_PTR(&mod_pax_col_ahsv_obj)},
    {MP_ROM_QSTR(MP_QSTR_col_hsv_alt), MP_ROM_PTR(&mod_pax_col_hsv_alt_obj)},
    {MP_ROM_QSTR(MP_QSTR_col_ahsv_alt), MP_ROM_PTR(&mod_pax_col_ahsv_alt_obj)},
    {MP_ROM_QSTR(MP_QSTR_undo_ahsv), MP_ROM_PTR(&mod_pax_undo_ahsv_obj)},
    {MP_ROM_QSTR(MP_QSTR_undo_hsv), MP_ROM_PTR(&mod_pax_undo_hsv_obj)},
    {MP_ROM_QSTR(MP_QSTR_undo_ahsv_alt), MP_ROM_PTR(&mod_pax_undo_ahsv_alt_obj)},
    {MP_ROM_QSTR(MP_QSTR_undo_hsv_alt), MP_ROM_PTR(&mod_pax_undo_hsv_alt_obj)},
    {MP_ROM_QSTR(MP_QSTR_col_lerp), MP_ROM_PTR(&mod_pax_col_lerp_obj)},
    {MP_ROM_QSTR(MP_QSTR_col_merge), MP_ROM_PTR(&mod_pax_col_merge_obj)},
    {MP_ROM_QSTR(MP_QSTR_col_tint), MP_ROM_PTR(&mod_pax_col_tint_obj)},
    {MP_ROM_QSTR(MP_QSTR_col_reduce_alpha), MP_ROM_PTR(&mod_pax_col_reduce_alpha_obj)},
    {MP_ROM_QSTR(MP_QSTR_closest_in_palette), MP_ROM_PTR(&mod_pax_closest_in_palette_obj)},

    // Matrices, vectors and rectangles.
    {MP_ROM_QSTR(MP_QSTR_matrix_2d_identity), MP_ROM_PTR(&mod_pax_matrix_2d_identity_obj)},
    {MP_ROM_QSTR(MP_QSTR_matrix_2d_scale), MP_ROM_PTR(&mod_pax_matrix_2d_scale_obj)},
    {MP_ROM_QSTR(MP_QSTR_matrix_2d_translate), MP_ROM_PTR(&mod_pax_matrix_2d_translate_obj)},
    {MP_ROM_QSTR(MP_QSTR_matrix_2d_shear), MP_ROM_PTR(&mod_pax_matrix_2d_shear_obj)},
    {MP_ROM_QSTR(MP_QSTR_matrix_2d_rotate), MP_ROM_PTR(&mod_pax_matrix_2d_rotate_obj)},
    {MP_ROM_QSTR(MP_QSTR_matrix_2d_multiply), MP_ROM_PTR(&mod_pax_matrix_2d_multiply_obj)},
    {MP_ROM_QSTR(MP_QSTR_matrix_2d_transform), MP_ROM_PTR(&mod_pax_matrix_2d_transform_obj)},
    {MP_ROM_QSTR(MP_QSTR_matrix_2d_transform_alt), MP_ROM_PTR(&mod_pax_matrix_2d_transform_alt_obj)},
    {MP_ROM_QSTR(MP_QSTR_matrix_2d_is_identity), MP_ROM_PTR(&mod_pax_matrix_2d_is_identity_obj)},
    {MP_ROM_QSTR(MP_QSTR_matrix_2d_is_identity1), MP_ROM_PTR(&mod_pax_matrix_2d_is_identity1_obj)},
    {MP_ROM_QSTR(MP_QSTR_matrix_2d_is_identity2), MP_ROM_PTR(&mod_pax_matrix_2d_is_identity2_obj)},
    {MP_ROM_QSTR(MP_QSTR_recti_abs), MP_ROM_PTR(&mod_pax_recti_abs_obj)},
    {MP_ROM_QSTR(MP_QSTR_rectf_abs), MP_ROM_PTR(&mod_pax_rectf_abs_obj)},
    {MP_ROM_QSTR(MP_QSTR_recti_intersect), MP_ROM_PTR(&mod_pax_recti_intersect_obj)},
    {MP_ROM_QSTR(MP_QSTR_rectf_intersect), MP_ROM_PTR(&mod_pax_rectf_intersect_obj)},
    {MP_ROM_QSTR(MP_QSTR_vec2f_unify), MP_ROM_PTR(&mod_pax_vec2f_unify_obj)},

    // Orientation helpers.
    {MP_ROM_QSTR(MP_QSTR_orient_flip_h), MP_ROM_PTR(&mod_pax_orient_flip_h_obj)},
    {MP_ROM_QSTR(MP_QSTR_orient_flip_v), MP_ROM_PTR(&mod_pax_orient_flip_v_obj)},
    {MP_ROM_QSTR(MP_QSTR_orient_rot_ccw), MP_ROM_PTR(&mod_pax_orient_rot_ccw_obj)},
    {MP_ROM_QSTR(MP_QSTR_orient_rot_cw), MP_ROM_PTR(&mod_pax_orient_rot_cw_obj)},
    {MP_ROM_QSTR(MP_QSTR_orient_rot_half), MP_ROM_PTR(&mod_pax_orient_rot_half_obj)},
    {MP_ROM_QSTR(MP_QSTR_orient_inverse), MP_ROM_PTR(&mod_pax_orient_inverse_obj)},

    // Shapes without a buffer.
    {MP_ROM_QSTR(MP_QSTR_vectorise_bezier), MP_ROM_PTR(&mod_pax_vectorise_bezier_obj)},
    {MP_ROM_QSTR(MP_QSTR_vectorise_bezier_part), MP_ROM_PTR(&mod_pax_vectorise_bezier_part_obj)},
    {MP_ROM_QSTR(MP_QSTR_vectorise_circle), MP_ROM_PTR(&mod_pax_vectorise_circle_obj)},
    {MP_ROM_QSTR(MP_QSTR_vectorise_arc), MP_ROM_PTR(&mod_pax_vectorise_arc_obj)},
    {MP_ROM_QSTR(MP_QSTR_transform_shape), MP_ROM_PTR(&mod_pax_transform_shape_obj)},
    {MP_ROM_QSTR(MP_QSTR_triang_concave), MP_ROM_PTR(&mod_pax_triang_concave_obj)},

    // Text and fonts.
    {MP_ROM_QSTR(MP_QSTR_text_size), MP_ROM_PTR(&mod_pax_text_size_obj)},
    {MP_ROM_QSTR(MP_QSTR_text_size_adv), MP_ROM_PTR(&mod_pax_text_size_adv_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_font), MP_ROM_PTR(&mod_pax_get_font_obj)},
    {MP_ROM_QSTR(MP_QSTR_load_font), MP_ROM_PTR(&mod_pax_load_font_obj)},
    {MP_ROM_QSTR(MP_QSTR_store_font), MP_ROM_PTR(&mod_pax_store_font_obj)},
    {MP_ROM_QSTR(MP_QSTR_FONTS), MP_ROM_PTR(&mod_pax_fonts_tuple)},
    {MP_ROM_QSTR(MP_QSTR_FONT_SKY), MP_ROM_PTR(&mod_pax_font_sky_obj)},
    {MP_ROM_QSTR(MP_QSTR_FONT_SKY_MONO), MP_ROM_PTR(&mod_pax_font_sky_mono_obj)},
    {MP_ROM_QSTR(MP_QSTR_FONT_MARKER), MP_ROM_PTR(&mod_pax_font_marker_obj)},
    {MP_ROM_QSTR(MP_QSTR_FONT_SAIRA_CONDENSED), MP_ROM_PTR(&mod_pax_font_saira_condensed_obj)},
    {MP_ROM_QSTR(MP_QSTR_FONT_SAIRA_REGULAR), MP_ROM_PTR(&mod_pax_font_saira_regular_obj)},
    {MP_ROM_QSTR(MP_QSTR_FONT_DEFAULT), MP_ROM_PTR(&mod_pax_font_sky_obj)},

    // Shaders.
    {MP_ROM_QSTR(MP_QSTR_shader_texture), MP_ROM_PTR(&mod_pax_shader_texture_obj)},
    {MP_ROM_QSTR(MP_QSTR_shader_texture_op), MP_ROM_PTR(&mod_pax_shader_texture_op_obj)},

    // Buffer types (enum pax_buf_type).
    {MP_ROM_QSTR(MP_QSTR_BUF_1_PAL), MP_ROM_INT(PAX_BUF_1_PAL)},
    {MP_ROM_QSTR(MP_QSTR_BUF_2_PAL), MP_ROM_INT(PAX_BUF_2_PAL)},
    {MP_ROM_QSTR(MP_QSTR_BUF_4_PAL), MP_ROM_INT(PAX_BUF_4_PAL)},
    {MP_ROM_QSTR(MP_QSTR_BUF_8_PAL), MP_ROM_INT(PAX_BUF_8_PAL)},
    {MP_ROM_QSTR(MP_QSTR_BUF_16_PAL), MP_ROM_INT(PAX_BUF_16_PAL)},
    {MP_ROM_QSTR(MP_QSTR_BUF_1_GREY), MP_ROM_INT(PAX_BUF_1_GREY)},
    {MP_ROM_QSTR(MP_QSTR_BUF_2_GREY), MP_ROM_INT(PAX_BUF_2_GREY)},
    {MP_ROM_QSTR(MP_QSTR_BUF_4_GREY), MP_ROM_INT(PAX_BUF_4_GREY)},
    {MP_ROM_QSTR(MP_QSTR_BUF_8_GREY), MP_ROM_INT(PAX_BUF_8_GREY)},
    {MP_ROM_QSTR(MP_QSTR_BUF_8_332RGB), MP_ROM_INT(PAX_BUF_8_332RGB)},
    {MP_ROM_QSTR(MP_QSTR_BUF_16_565RGB), MP_ROM_INT(PAX_BUF_16_565RGB)},
    {MP_ROM_QSTR(MP_QSTR_BUF_24_888RGB), MP_ROM_INT(PAX_BUF_24_888RGB)},
    {MP_ROM_QSTR(MP_QSTR_BUF_4_1111ARGB), MP_ROM_INT(PAX_BUF_4_1111ARGB)},
    {MP_ROM_QSTR(MP_QSTR_BUF_8_2222ARGB), MP_ROM_INT(PAX_BUF_8_2222ARGB)},
    {MP_ROM_QSTR(MP_QSTR_BUF_16_4444ARGB), MP_ROM_INT(PAX_BUF_16_4444ARGB)},
    {MP_ROM_QSTR(MP_QSTR_BUF_32_8888ARGB), MP_ROM_INT(PAX_BUF_32_8888ARGB)},
    {MP_ROM_QSTR(MP_QSTR_BUF_SUBTYPE_PALETTE), MP_ROM_INT(PAX_BUF_SUBTYPE_PALETTE)},
    {MP_ROM_QSTR(MP_QSTR_BUF_SUBTYPE_GREY), MP_ROM_INT(PAX_BUF_SUBTYPE_GREY)},
    {MP_ROM_QSTR(MP_QSTR_BUF_SUBTYPE_COLOR), MP_ROM_INT(PAX_BUF_SUBTYPE_COLOR)},

    // Orientations (enum pax_orientation and its aliases).
    {MP_ROM_QSTR(MP_QSTR_O_UPRIGHT), MP_ROM_INT(PAX_O_UPRIGHT)},
    {MP_ROM_QSTR(MP_QSTR_O_ROT_CCW), MP_ROM_INT(PAX_O_ROT_CCW)},
    {MP_ROM_QSTR(MP_QSTR_O_ROT_HALF), MP_ROM_INT(PAX_O_ROT_HALF)},
    {MP_ROM_QSTR(MP_QSTR_O_ROT_CW), MP_ROM_INT(PAX_O_ROT_CW)},
    {MP_ROM_QSTR(MP_QSTR_O_FLIP_H), MP_ROM_INT(PAX_O_FLIP_H)},
    {MP_ROM_QSTR(MP_QSTR_O_ROT_CCW_FLIP_H), MP_ROM_INT(PAX_O_ROT_CCW_FLIP_H)},
    {MP_ROM_QSTR(MP_QSTR_O_ROT_HALF_FLIP_H), MP_ROM_INT(PAX_O_ROT_HALF_FLIP_H)},
    {MP_ROM_QSTR(MP_QSTR_O_ROT_CW_FLIP_H), MP_ROM_INT(PAX_O_ROT_CW_FLIP_H)},
    {MP_ROM_QSTR(MP_QSTR_O_FLIP_V), MP_ROM_INT(PAX_O_FLIP_V)},
    {MP_ROM_QSTR(MP_QSTR_O_ROT_CCW_FLIP_V), MP_ROM_INT(PAX_O_ROT_CCW_FLIP_V)},
    {MP_ROM_QSTR(MP_QSTR_O_ROT_HALF_FLIP_V), MP_ROM_INT(PAX_O_ROT_HALF_FLIP_V)},
    {MP_ROM_QSTR(MP_QSTR_O_ROT_CW_FLIP_V), MP_ROM_INT(PAX_O_ROT_CW_FLIP_V)},
    {MP_ROM_QSTR(MP_QSTR_O_FLIP_H_ROT_CCW), MP_ROM_INT(PAX_O_FLIP_H_ROT_CCW)},
    {MP_ROM_QSTR(MP_QSTR_O_FLIP_H_ROT_HALF), MP_ROM_INT(PAX_O_FLIP_H_ROT_HALF)},
    {MP_ROM_QSTR(MP_QSTR_O_FLIP_H_ROT_CW), MP_ROM_INT(PAX_O_FLIP_H_ROT_CW)},
    {MP_ROM_QSTR(MP_QSTR_O_FLIP_V_ROT_CCW), MP_ROM_INT(PAX_O_FLIP_V_ROT_CCW)},
    {MP_ROM_QSTR(MP_QSTR_O_FLIP_V_ROT_HALF), MP_ROM_INT(PAX_O_FLIP_V_ROT_HALF)},
    {MP_ROM_QSTR(MP_QSTR_O_FLIP_V_ROT_CW), MP_ROM_INT(PAX_O_FLIP_V_ROT_CW)},

    // Text alignment (enum pax_text_align).
    {MP_ROM_QSTR(MP_QSTR_ALIGN_BEGIN), MP_ROM_INT(PAX_ALIGN_BEGIN)},
    {MP_ROM_QSTR(MP_QSTR_ALIGN_CENTER), MP_ROM_INT(PAX_ALIGN_CENTER)},
    {MP_ROM_QSTR(MP_QSTR_ALIGN_END), MP_ROM_INT(PAX_ALIGN_END)},

    // reset_2d() argument.
    {MP_ROM_QSTR(MP_QSTR_RESET_TOP), MP_ROM_INT(PAX_RESET_TOP)},
    {MP_ROM_QSTR(MP_QSTR_RESET_ALL), MP_ROM_INT(PAX_RESET_ALL)},

    // Error codes (get_err()).
    {MP_ROM_QSTR(MP_QSTR_OK), MP_ROM_INT(PAX_OK)},
    {MP_ROM_QSTR(MP_QSTR_ERR_UNKNOWN), MP_ROM_INT(PAX_ERR_UNKNOWN)},
    {MP_ROM_QSTR(MP_QSTR_ERR_NOBUF), MP_ROM_INT(PAX_ERR_NOBUF)},
    {MP_ROM_QSTR(MP_QSTR_ERR_NOMEM), MP_ROM_INT(PAX_ERR_NOMEM)},
    {MP_ROM_QSTR(MP_QSTR_ERR_PARAM), MP_ROM_INT(PAX_ERR_PARAM)},
    {MP_ROM_QSTR(MP_QSTR_ERR_INF), MP_ROM_INT(PAX_ERR_INF)},
    {MP_ROM_QSTR(MP_QSTR_ERR_BOUNDS), MP_ROM_INT(PAX_ERR_BOUNDS)},
    {MP_ROM_QSTR(MP_QSTR_ERR_UNDERFLOW), MP_ROM_INT(PAX_ERR_UNDERFLOW)},
    {MP_ROM_QSTR(MP_QSTR_ERR_NODATA), MP_ROM_INT(PAX_ERR_NODATA)},
    {MP_ROM_QSTR(MP_QSTR_ERR_DECODE), MP_ROM_INT(PAX_ERR_DECODE)},
    {MP_ROM_QSTR(MP_QSTR_ERR_UNSUPPORTED), MP_ROM_INT(PAX_ERR_UNSUPPORTED)},
    {MP_ROM_QSTR(MP_QSTR_ERR_CORRUPT), MP_ROM_INT(PAX_ERR_CORRUPT)},
    {MP_ROM_QSTR(MP_QSTR_ERR_ENCODE), MP_ROM_INT(PAX_ERR_ENCODE)},

    // Version of the PAX library.
    {MP_ROM_QSTR(MP_QSTR_VERSION_MAJOR), MP_ROM_INT(PAX_VERSION_MAJOR)},
    {MP_ROM_QSTR(MP_QSTR_VERSION_MINOR), MP_ROM_INT(PAX_VERSION_MINOR)},
    {MP_ROM_QSTR(MP_QSTR_VERSION_PATCH), MP_ROM_INT(PAX_VERSION_PATCH)},
};
static MP_DEFINE_CONST_DICT(mp_module_pax_globals, mp_module_pax_globals_table);

const mp_obj_module_t mp_module_pax = {
    .base    = {&mp_type_module},
    .globals = (mp_obj_dict_t *)&mp_module_pax_globals,
};

MP_REGISTER_MODULE(MP_QSTR_pax, mp_module_pax);
