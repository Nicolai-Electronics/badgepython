/*
 * Minimal port-provided filesystem glue required by py/builtinimport.c and
 * py/builtin.h.
 *
 * The "embed" port has MICROPY_VFS disabled (see port/mpconfigport.h): there
 * is no mount table / current-working-directory abstraction, since ESP-IDF
 * already exposes a single flat POSIX filesystem (newlib + esp_vfs), with
 * e.g. "/int" mounted as a real path by the application (main/main.c). So
 * instead of going through extmod/vfs.c, these functions call straight into
 * the real POSIX functions (stat(), open(), ...) exposed by ESP-IDF, via the
 * posix file helpers in extmod/vfs_posix_file.c (enabled with
 * MICROPY_VFS_POSIX=1) and the posix reader in py/reader.c (enabled with
 * MICROPY_READER_POSIX=1).
 */

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>

#include "extmod/vfs_posix.h"
#include "py/builtin.h"
#include "py/lexer.h"
#include "py/mperrno.h"
#include "py/reader.h"
#include "py/runtime.h"

#include "port_path.h"

// Paths from Python can be relative to the current directory kept by the
// port (os.chdir(), see port_path.h), so every function here resolves them
// before passing them to the C library.

mp_import_stat_t mp_import_stat(const char *path) {
    vstr_t abspath;
    vstr_init(&abspath, MP_PORT_PATH_MAX);
    mp_port_path_resolve(path, &abspath);
    struct stat st;
    int         res = stat(vstr_null_terminated_str(&abspath), &st);
    vstr_clear(&abspath);
    if (res != 0) {
        return MP_IMPORT_STAT_NO_EXIST;
    }
    if (S_ISDIR(st.st_mode)) {
        return MP_IMPORT_STAT_DIR;
    }
    return MP_IMPORT_STAT_FILE;
}

// py/lexer.c provides mp_lexer_new_from_file() on top of mp_reader_new_file()
// when MICROPY_READER_POSIX is set, but mp_reader_new_file() itself (the
// filename -> fd opening step) is normally provided by the VFS layer
// (extmod/vfs.c) when MICROPY_VFS_POSIX is set. Since MICROPY_VFS is
// disabled here, provide it directly with a plain POSIX open().
void mp_reader_new_file(mp_reader_t *reader, qstr filename) {
    vstr_t abspath;
    vstr_init(&abspath, MP_PORT_PATH_MAX);
    mp_port_path_resolve(qstr_str(filename), &abspath);
    int fd = open(vstr_null_terminated_str(&abspath), O_RDONLY, 0644);
    vstr_clear(&abspath);
    if (fd < 0) {
        mp_raise_OSError_with_filename(errno, qstr_str(filename));
    }
    mp_reader_new_file_from_fd(reader, fd, true);
}

// Port-provided builtin open(): bypass the VFS mount-table layer entirely
// and hand the call straight to the posix file-object implementation, which
// itself just wraps open()/read()/write()/close()/lseek(). Like the posix
// VFS's own open(), only the "file" and "mode" arguments are used.
mp_obj_t mp_builtin_open(size_t n_args, const mp_obj_t *pos_args, mp_map_t *kw_args) {
    enum { ARG_file, ARG_mode };
    static const mp_arg_t allowed_args[] = {
        { MP_QSTR_file, MP_ARG_OBJ | MP_ARG_REQUIRED, {.u_rom_obj = MP_ROM_NONE} },
        { MP_QSTR_mode, MP_ARG_OBJ, {.u_rom_obj = MP_ROM_QSTR(MP_QSTR_r)} },
        { MP_QSTR_buffering, MP_ARG_INT, {.u_int = -1} },
        { MP_QSTR_encoding, MP_ARG_OBJ, {.u_rom_obj = MP_ROM_NONE} },
    };
    mp_arg_val_t args[MP_ARRAY_SIZE(allowed_args)];
    mp_arg_parse_all(n_args, pos_args, kw_args, MP_ARRAY_SIZE(allowed_args), allowed_args, args);
    mp_obj_t file = args[ARG_file].u_obj;
    if (mp_obj_is_str(file)) {
        // A file name (rather than a file descriptor number).
        vstr_t abspath;
        vstr_init(&abspath, MP_PORT_PATH_MAX);
        mp_port_path_resolve(mp_obj_str_get_str(file), &abspath);
        file = mp_obj_new_str_from_vstr(&abspath);
    }
    return mp_vfs_posix_file_open(&mp_type_vfs_posix_textio, file, args[ARG_mode].u_obj);
}
MP_DEFINE_CONST_FUN_OBJ_KW(mp_builtin_open_obj, 1, mp_builtin_open);
