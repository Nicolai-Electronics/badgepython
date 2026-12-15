/*
 * Public API for the MicroPython REPL integration.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Starts the MicroPython REPL in its own FreeRTOS task, reading from and
// writing to stdin/stdout (the console peripheral configured for the
// target in sdkconfig, e.g. UART or USB Serial/JTAG). Safe to call once
// from app_main(); the REPL task runs for the lifetime of the application.
void mp_repl_start(void);

// Like mp_repl_start(), but runs a Python module instead of /int/boot.py and
// /int/main.py:
//  - the `num_paths` directories in `paths` are added to sys.path right
//    after '' and before the default entries (".frozen", "/int" and
//    "/int/lib"), so modules in them take precedence;
//  - then `module` is imported, which runs it. For a package (a directory
//    containing __init__.py, in one of the sys.path directories) that runs
//    its __init__.py.
// Like main.py, the module runs again after every soft reset (Ctrl-D or
// sys.exit()), and the REPL takes over once it returns or raises. The
// strings are copied, so they don't need to outlive the call. At most 8
// paths. Returns false (and doesn't start anything) on invalid arguments or
// when out of memory. Call this or mp_repl_start(), not both.
bool mp_repl_start_module(const char *const *paths, size_t num_paths, const char *module);

#ifdef __cplusplus
}
#endif
