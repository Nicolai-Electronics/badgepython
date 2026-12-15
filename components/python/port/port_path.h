/*
 * Current working directory for this port. ESP-IDF has no working directory
 * (its chdir() fails with ENOSYS and getcwd() always returns "/"), so the
 * port keeps one itself: os.chdir()/os.getcwd() (modules/modos.c) change and
 * read it, and every place that passes a path from Python to the C library
 * (the os functions, open() and import, see port_stubs.c) resolves relative
 * paths against it first.
 */

#pragma once

#include "py/misc.h"

// Longest path, including the terminating NUL, that the port works with.
#define MP_PORT_PATH_MAX (256)

// Appends the absolute, normalised form of `path` (relative paths taken
// relative to the current directory, "." and ".." resolved, duplicate and
// trailing slashes removed) to `out`. Raises OSError(ENAMETOOLONG) if the
// result is longer than MP_PORT_PATH_MAX - 1.
void mp_port_path_resolve(const char *path, vstr_t *out);

// The current directory: an absolute, normalised path.
const char *mp_port_path_getcwd(void);

// Sets the current directory. `path` must already be absolute and
// normalised (see mp_port_path_resolve()).
void mp_port_path_setcwd(const char *path);
