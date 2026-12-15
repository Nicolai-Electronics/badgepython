/*
 * Port HAL header (MICROPY_MPHALPORT_H, see port/mpconfigport.h), used in
 * place of the embed port's own port/mphalport.h.
 *
 * Kept in components/python/port so it survives regeneration of
 * components/python/micropython by build_python.sh. It is included both by
 * the ESP-IDF build and by build_python.sh's host-side qstr pass, so it must
 * not include any ESP-IDF headers.
 */
#pragma once

// Keep everything the embed port's header provides (it disables the
// extmod/virtpin.h dependency).
#include "port/mphalport.h"

// mp_interrupt_char and mp_hal_set_interrupt_char(), used by pyexec.c. The
// implementation lives in port/mphal_console.c (not in upstream's
// shared/runtime/interrupt_char.c; see there for why).
#include "shared/runtime/interrupt_char.h"

// Installs the console driver (USB Serial/JTAG or UART, per sdkconfig) and
// starts the stdin reader task. Called once by mp_repl_start(), before the
// MicroPython task starts. Implemented in port/mphal_console.c.
void mp_hal_console_init(void);

// For the display console (port/display_console.c): whether the MicroPython
// task is waiting for console input right now (in mp_hal_stdin_rx_chr()),
// and adding input as if it had been typed on the console (Ctrl-C included).
// Implemented in port/mphal_console.c.
#include <stdbool.h>
#include <stddef.h>
bool mp_hal_stdin_waiting(void);
void mp_hal_stdin_inject(const char *data, size_t len);

// The application version as shown in the banner and os.uname(), e.g.
// "v1.2.3" (from esp_app_get_description()). Implemented in repl/mp_repl.c.
const char *mp_port_app_version(void);

// Prints the REPL's startup banner line ("BadgePython <app version> for
// <board>"). Called by the package's copy of shared/runtime/pyexec.c, which
// build_python.sh patches to call it. Implemented in repl/mp_repl.c.
void mp_port_print_banner(void);
