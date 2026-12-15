/*
 * Public C API of the "pax" MicroPython module (components/python/modules/
 * modpax.c), for use by the application.
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct pax_buf;

// Registers the application's display framebuffer (main/main.c's `fb`) as
// the default buffer for the `pax` module. Every pax drawing function, and
// bsp.display_blit(), uses this buffer when Python doesn't pass one.
//
// Call this once, after initialising the buffer and before starting the
// REPL (mp_repl_start()). The buffer must stay valid for the life of the
// firmware. If the board has no display, pass the uninitialised buffer (or
// NULL): pax calls without an explicit buffer then raise an OSError.
void mp_pax_set_default_buffer(struct pax_buf *buf);

#ifdef __cplusplus
}
#endif
