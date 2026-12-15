/*
 * Internal header of the "pax" MicroPython module (modpax.c), for the other
 * modules that work with pax buffers (bsp.display_blit() in
 * modbsp_display.c).
 */

#pragma once

#include <stdbool.h>

#include "py/obj.h"

#include "bsp/display.h"
#include "pax_types.h"

// The pax.Buffer type.
extern const mp_obj_type_t mod_pax_buffer_type;

// Returns the pax buffer behind a pax.Buffer argument, or the default
// (display) buffer if `obj` is None. Raises if `obj` isn't a pax.Buffer, if
// the buffer was destroyed, or if `obj` is None and there is no display
// framebuffer.
pax_buf_t *mod_pax_buffer_arg(mp_obj_t obj);

// Maps a BSP display color format to the PAX buffer type with the same
// memory layout, in the same way main/main.c does when it creates the
// display framebuffer. Returns false for formats PAX can't represent.
bool mod_pax_type_from_display_format(bsp_display_color_format_t format, pax_buf_type_t *type);

// Frees every pax buffer and font still owned by Python. Called when the VM
// shuts down (MICROPY_PORT_DEINIT_FUNC, see mpconfigport.h), because a soft
// reset discards the GC heap without running finalisers.
void mod_pax_vm_deinit(void);
