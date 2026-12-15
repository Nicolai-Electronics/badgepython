/*
 * Current working directory and path resolution; see port_path.h.
 */

#include <errno.h>
#include <string.h>

#include "py/runtime.h"

#include "port_path.h"

static char mp_port_cwd[MP_PORT_PATH_MAX] = "/";

const char *mp_port_path_getcwd(void) {
    return mp_port_cwd;
}

void mp_port_path_setcwd(const char *path) {
    strlcpy(mp_port_cwd, path, sizeof(mp_port_cwd));
}

// Appends the components of `path` (separated by slashes) to the absolute
// path being built in `buf`/`*len`, applying "." and "..". Returns false if
// the result doesn't fit.
static bool mp_port_path_append(char *buf, size_t *len, const char *path) {
    while (*path) {
        while (*path == '/') {
            path++;
        }
        const char *end = path;
        while (*end && *end != '/') {
            end++;
        }
        size_t n = end - path;
        if (n == 0 || (n == 1 && path[0] == '.')) {
            // Nothing, or "." (this directory).
        } else if (n == 2 && path[0] == '.' && path[1] == '.') {
            // "..": drop the last component (but never go above "/").
            while (*len > 0 && buf[*len - 1] != '/') {
                (*len)--;
            }
            if (*len > 0) {
                (*len)--;
            }
        } else {
            if (*len + 1 + n >= MP_PORT_PATH_MAX) {
                return false;
            }
            buf[(*len)++] = '/';
            memcpy(buf + *len, path, n);
            *len += n;
        }
        path = end;
    }
    return true;
}

void mp_port_path_resolve(const char *path, vstr_t *out) {
    char   buf[MP_PORT_PATH_MAX];
    size_t len = 0;
    bool   ok  = true;
    if (path[0] != '/') {
        ok = mp_port_path_append(buf, &len, mp_port_cwd);
    }
    ok = ok && mp_port_path_append(buf, &len, path);
    if (!ok) {
        mp_raise_OSError(ENAMETOOLONG);
    }
    if (len == 0) {
        vstr_add_byte(out, '/');
    } else {
        vstr_add_strn(out, buf, len);
    }
}
