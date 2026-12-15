/*
 * On-screen REPL console (CONFIG_MICROPYTHON_DISPLAY_CONSOLE): shows
 * everything written to stdout on the display and, on boards with a
 * keyboard, turns keyboard input into console input while the REPL (or
 * input()) waits for it. See display_console.c.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "sdkconfig.h"

#if CONFIG_MICROPYTHON_DISPLAY_CONSOLE

#include "bsp/input.h"

// Sets up the console (its own display buffer and render task). Call once,
// before the REPL starts. Does nothing on boards without a usable display.
void mp_display_console_init(void);

// Adds stdout output to the console. Called for everything the REPL and
// Python print, in addition to sending it to the serial console.
void mp_display_console_write(const char *str, size_t len);

// Offers an input event from the BSP's event queue to the console (called
// by the bsp module's input task for every event). Returns true if the
// console used it as console input (or as Ctrl-C), in which case it must not
// be passed on to Python.
bool mp_display_console_input_event(const bsp_input_event_t *event);

// Python is about to send its own image to the display: stop drawing the
// console (until mp_display_console_show()) and wait until it isn't
// drawing. Must be followed by mp_display_console_blit_end() once the blit
// has been started.
void mp_display_console_blit_begin(void);
void mp_display_console_blit_end(void);

// Shows the console on the display again (redrawing it completely).
void mp_display_console_show(void);

#endif // CONFIG_MICROPYTHON_DISPLAY_CONSOLE
