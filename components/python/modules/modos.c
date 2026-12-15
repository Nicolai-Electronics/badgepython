/*
 * "os" MicroPython module: files, directories and system information.
 *
 * Upstream's extmod/modos.c is built on the VFS mount-table layer
 * (extmod/vfs.c), which this port doesn't use: ESP-IDF already exposes a
 * single POSIX file system (newlib + esp_vfs, with the internal FAT file
 * system mounted at /int by main/main.c), see port/mpconfigport.h. So this
 * module provides the same Python API directly on top of the POSIX calls
 * (opendir/readdir, stat, mkdir, rmdir, unlink, rename) instead.
 *
 * ESP-IDF has no working directory (its chdir() fails with ENOSYS), so the
 * port keeps one itself (port/port_path.c); os.chdir() changes it, and
 * relative paths are resolved against it here, in open() and in import.
 *
 * Not available: mount()/umount() and the VfsFat/VfsLfs2/VfsPosix classes
 * (no VFS layer; the file systems are mounted by the firmware), dupterm()
 * (no hook in the console HAL) and statvfs() for anything but FAT mounts.
 */

#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "py/mpconfig.h"
#include "py/mphal.h"
#include "py/obj.h"
#include "py/objstr.h"
#include "py/objtuple.h"
#include "py/runtime.h"
#include "extmod/vfs.h"
#include "genhdr/mpversion.h"

#include "esp_idf_version.h"
#include "esp_random.h"
#include "esp_vfs_fat.h"
#include "port_path.h"

// Mount points that os.listdir("/") reports (ESP-IDF's VFS has no real root
// directory to list) if they are mounted, i.e. if they can be opened.
static const char *const mod_os_root_entries[] = {"int", "sd"};

// Resolves a Python path argument (relative to the current directory) into
// `out`, which the caller must vstr_clear().
static const char *mod_os_resolve(mp_obj_t path_in, vstr_t *out) {
    vstr_init(out, MP_PORT_PATH_MAX);
    mp_port_path_resolve(mp_obj_str_get_str(path_in), out);
    return vstr_null_terminated_str(out);
}

// Raises OSError(err), like upstream's os functions do. (Not
// mp_raise_OSError_with_filename(): its message reads "can't open <path>",
// which is wrong for e.g. rmdir().)
static NORETURN void mod_os_raise(int err, const char *path) {
    (void)path;
    mp_raise_OSError(err);
}

/******************************************************************************/
// Directories

// The iterator returned by os.ilistdir().
typedef struct _mod_os_ilistdir_it_t {
    mp_obj_base_t   base;
    mp_fun_1_t      iternext;
    mp_fun_1_t      finaliser;
    DIR            *dir;       // NULL once exhausted or closed
    size_t          root_next; // listing "/": next entry of mod_os_root_entries
    bool            is_root;
    char            path[MP_PORT_PATH_MAX];
} mod_os_ilistdir_it_t;

// Builds the (name, type, inode, size) tuple for one directory entry.
static mp_obj_t mod_os_dir_entry(mod_os_ilistdir_it_t *self, const char *name, int type) {
    // Room for the directory, a slash and the longest name readdir() returns.
    char   full[MP_PORT_PATH_MAX + 1 + sizeof(((struct dirent *)0)->d_name)];
    size_t dir_len = strlen(self->path);
    snprintf(full, sizeof(full), "%s%s%s", self->path, dir_len > 1 ? "/" : "", name);
    mp_int_t    size = 0;
    struct stat st;
    if (stat(full, &st) == 0) {
        if (type == 0) {
            type = S_ISDIR(st.st_mode) ? MP_S_IFDIR : MP_S_IFREG;
        }
        if (!S_ISDIR(st.st_mode)) {
            size = st.st_size;
        }
    }
    mp_obj_t items[4] = {
        mp_obj_new_str_from_cstr(name),
        MP_OBJ_NEW_SMALL_INT(type),
        MP_OBJ_NEW_SMALL_INT(0),
        mp_obj_new_int(size),
    };
    return mp_obj_new_tuple(4, items);
}

static mp_obj_t mod_os_ilistdir_it_iternext(mp_obj_t self_in) {
    mod_os_ilistdir_it_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->is_root) {
        while (self->root_next < MP_ARRAY_SIZE(mod_os_root_entries)) {
            const char *name = mod_os_root_entries[self->root_next++];
            char        mount[16];
            snprintf(mount, sizeof(mount), "/%s", name);
            DIR *dir = opendir(mount);
            if (dir != NULL) {
                closedir(dir);
                return mod_os_dir_entry(self, name, MP_S_IFDIR);
            }
        }
        return MP_OBJ_STOP_ITERATION;
    }
    while (self->dir != NULL) {
        struct dirent *entry = readdir(self->dir);
        if (entry == NULL) {
            closedir(self->dir);
            self->dir = NULL;
            break;
        }
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        int type = 0;
        if (entry->d_type == DT_DIR) {
            type = MP_S_IFDIR;
        } else if (entry->d_type == DT_REG) {
            type = MP_S_IFREG;
        }
        return mod_os_dir_entry(self, entry->d_name, type);
    }
    return MP_OBJ_STOP_ITERATION;
}

// Closes the directory if the iterator is garbage collected before the end.
static mp_obj_t mod_os_ilistdir_it_del(mp_obj_t self_in) {
    mod_os_ilistdir_it_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->dir != NULL) {
        closedir(self->dir);
        self->dir = NULL;
    }
    return mp_const_none;
}

// os.ilistdir([path]) -> iterator of (name, type, inode, size)
static mp_obj_t mod_os_ilistdir(size_t n_args, const mp_obj_t *args) {
    vstr_t      path_vstr;
    const char *path = mod_os_resolve(n_args > 0 ? args[0] : MP_OBJ_NEW_QSTR(MP_QSTR__dot_), &path_vstr);

    mod_os_ilistdir_it_t *it = mp_obj_malloc_with_finaliser(mod_os_ilistdir_it_t, &mp_type_polymorph_iter_with_finaliser);
    it->iternext             = mod_os_ilistdir_it_iternext;
    it->finaliser            = mod_os_ilistdir_it_del;
    it->dir                  = NULL;
    it->root_next            = 0;
    it->is_root              = strcmp(path, "/") == 0;
    strlcpy(it->path, path, sizeof(it->path));
    if (!it->is_root) {
        it->dir = opendir(path);
        if (it->dir == NULL) {
            int err = errno;
            vstr_clear(&path_vstr);
            mod_os_raise(err, it->path);
        }
    }
    vstr_clear(&path_vstr);
    return MP_OBJ_FROM_PTR(it);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_os_ilistdir_obj, 0, 1, mod_os_ilistdir);

// os.listdir([path]) -> list of names
static mp_obj_t mod_os_listdir(size_t n_args, const mp_obj_t *args) {
    mp_obj_t iter  = mod_os_ilistdir(n_args, args);
    mp_obj_t names = mp_obj_new_list(0, NULL);
    mp_obj_t entry;
    while ((entry = mp_iternext(iter)) != MP_OBJ_STOP_ITERATION) {
        mp_obj_list_append(names, mp_obj_subscr(entry, MP_OBJ_NEW_SMALL_INT(0), MP_OBJ_SENTINEL));
    }
    return names;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_os_listdir_obj, 0, 1, mod_os_listdir);

// os.mkdir(path)
static mp_obj_t mod_os_mkdir(mp_obj_t path_in) {
    vstr_t      path_vstr;
    const char *path = mod_os_resolve(path_in, &path_vstr);
    if (mkdir(path, 0777) != 0) {
        mod_os_raise(errno, path);
    }
    vstr_clear(&path_vstr);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_os_mkdir_obj, mod_os_mkdir);

// os.rmdir(path): removes an empty directory.
static mp_obj_t mod_os_rmdir(mp_obj_t path_in) {
    vstr_t      path_vstr;
    const char *path = mod_os_resolve(path_in, &path_vstr);
    if (rmdir(path) != 0) {
        mod_os_raise(errno, path);
    }
    vstr_clear(&path_vstr);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_os_rmdir_obj, mod_os_rmdir);

// os.chdir(path)
static mp_obj_t mod_os_chdir(mp_obj_t path_in) {
    vstr_t      path_vstr;
    const char *path = mod_os_resolve(path_in, &path_vstr);
    if (strcmp(path, "/") != 0) {
        struct stat st;
        if (stat(path, &st) != 0) {
            mod_os_raise(errno, path);
        }
        if (!S_ISDIR(st.st_mode)) {
            mod_os_raise(ENOTDIR, path);
        }
    }
    mp_port_path_setcwd(path);
    vstr_clear(&path_vstr);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_os_chdir_obj, mod_os_chdir);

// os.getcwd() -> str
static mp_obj_t mod_os_getcwd(void) {
    return mp_obj_new_str_from_cstr(mp_port_path_getcwd());
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_os_getcwd_obj, mod_os_getcwd);

/******************************************************************************/
// Files

// os.remove(path)
static mp_obj_t mod_os_remove(mp_obj_t path_in) {
    vstr_t      path_vstr;
    const char *path = mod_os_resolve(path_in, &path_vstr);
    if (unlink(path) != 0) {
        mod_os_raise(errno, path);
    }
    vstr_clear(&path_vstr);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_os_remove_obj, mod_os_remove);

// os.rename(old_path, new_path)
static mp_obj_t mod_os_rename(mp_obj_t old_in, mp_obj_t new_in) {
    vstr_t      old_vstr, new_vstr;
    const char *old_path = mod_os_resolve(old_in, &old_vstr);
    const char *new_path = mod_os_resolve(new_in, &new_vstr);
    if (rename(old_path, new_path) != 0) {
        mod_os_raise(errno, old_path);
    }
    vstr_clear(&old_vstr);
    vstr_clear(&new_vstr);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_os_rename_obj, mod_os_rename);

// os.stat(path) -> (mode, ino, dev, nlink, uid, gid, size, atime, mtime, ctime)
static mp_obj_t mod_os_stat(mp_obj_t path_in) {
    vstr_t      path_vstr;
    const char *path = mod_os_resolve(path_in, &path_vstr);
    struct stat st;
    if (strcmp(path, "/") == 0) {
        // The VFS root isn't a real directory, but it behaves like one here.
        memset(&st, 0, sizeof(st));
        st.st_mode = S_IFDIR;
    } else if (stat(path, &st) != 0) {
        mod_os_raise(errno, path);
    }
    vstr_clear(&path_vstr);
    mp_obj_t items[10] = {
        MP_OBJ_NEW_SMALL_INT(S_ISDIR(st.st_mode) ? MP_S_IFDIR : MP_S_IFREG),
        MP_OBJ_NEW_SMALL_INT(0),
        MP_OBJ_NEW_SMALL_INT(0),
        MP_OBJ_NEW_SMALL_INT(0),
        MP_OBJ_NEW_SMALL_INT(0),
        MP_OBJ_NEW_SMALL_INT(0),
        mp_obj_new_int_from_uint(st.st_size),
        mp_obj_new_int_from_ll(st.st_atime),
        mp_obj_new_int_from_ll(st.st_mtime),
        mp_obj_new_int_from_ll(st.st_ctime),
    };
    return mp_obj_new_tuple(10, items);
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_os_stat_obj, mod_os_stat);

// os.statvfs(path) -> (bsize, frsize, blocks, bfree, bavail, files, ffree,
//                      favail, flag, namemax)
//
// Only for FAT file systems (the internal /int one, and an SD card at /sd):
// ESP-IDF has no generic statvfs(), only esp_vfs_fat_info() per mount point.
static mp_obj_t mod_os_statvfs(mp_obj_t path_in) {
    vstr_t      path_vstr;
    const char *path = mod_os_resolve(path_in, &path_vstr);
    // The mount point is the first path component.
    char        mount[MP_PORT_PATH_MAX];
    const char *end = strchr(path + 1, '/');
    size_t      len = end ? (size_t)(end - path) : strlen(path);
    memcpy(mount, path, len);
    mount[len]        = '\0';
    uint64_t total    = 0;
    uint64_t free     = 0;
    esp_err_t err     = esp_vfs_fat_info(mount, &total, &free);
    if (err != ESP_OK) {
        mod_os_raise(err == ESP_ERR_INVALID_STATE ? ENOENT : EINVAL, path);
    }
    vstr_clear(&path_vstr);
    const mp_int_t block = 4096;
    mp_obj_t items[10] = {
        MP_OBJ_NEW_SMALL_INT(block),
        MP_OBJ_NEW_SMALL_INT(block),
        mp_obj_new_int_from_ull(total / block),
        mp_obj_new_int_from_ull(free / block),
        mp_obj_new_int_from_ull(free / block),
        MP_OBJ_NEW_SMALL_INT(0),
        MP_OBJ_NEW_SMALL_INT(0),
        MP_OBJ_NEW_SMALL_INT(0),
        MP_OBJ_NEW_SMALL_INT(0),
        MP_OBJ_NEW_SMALL_INT(255),
    };
    return mp_obj_new_tuple(10, items);
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_os_statvfs_obj, mod_os_statvfs);

// os.sync(): files are written through to the flash when they are flushed
// or closed, so there is nothing else to do; provided for compatibility.
static mp_obj_t mod_os_sync(void) {
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_os_sync_obj, mod_os_sync);

/******************************************************************************/
// System

static const qstr mod_os_uname_fields[] = {
    MP_QSTR_sysname, MP_QSTR_nodename, MP_QSTR_release, MP_QSTR_version, MP_QSTR_machine,
};

// os.uname() -> (sysname, nodename, release, version, machine), with
// attribute access (os.uname().release). sysname and release identify
// BadgePython and its version (the same as the REPL banner); version names
// what it is built on (sys.version and sys.implementation still report the
// MicroPython version).
static mp_obj_t mod_os_uname(void) {
    char version[96];
    snprintf(version, sizeof(version), "MicroPython %s; ESP-IDF %s", MICROPY_GIT_TAG, esp_get_idf_version());
    mp_obj_t items[5] = {
        mp_obj_new_str_from_cstr("BadgePython"),
        mp_obj_new_str_from_cstr(MICROPY_HW_BOARD_NAME),
        mp_obj_new_str_from_cstr(mp_port_app_version()),
        mp_obj_new_str_from_cstr(version),
        mp_obj_new_str_from_cstr(MICROPY_HW_BOARD_NAME " with " MICROPY_HW_MCU_NAME),
    };
    return mp_obj_new_attrtuple(mod_os_uname_fields, 5, items);
}
static MP_DEFINE_CONST_FUN_OBJ_0(mod_os_uname_obj, mod_os_uname);

// os.urandom(n) -> bytes: n random bytes from the hardware random number
// generator.
static mp_obj_t mod_os_urandom(mp_obj_t n_in) {
    mp_int_t n = mp_obj_get_int(n_in);
    if (n < 0) {
        mp_raise_ValueError(MP_ERROR_TEXT("negative length"));
    }
    vstr_t vstr;
    vstr_init_len(&vstr, n);
    esp_fill_random(vstr.buf, n);
    return mp_obj_new_bytes_from_vstr(&vstr);
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_os_urandom_obj, mod_os_urandom);

static const mp_rom_map_elem_t mp_module_os_globals_table[] = {
    {MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_os)},
    {MP_ROM_QSTR(MP_QSTR_sep), MP_ROM_QSTR(MP_QSTR__slash_)},
    {MP_ROM_QSTR(MP_QSTR_uname), MP_ROM_PTR(&mod_os_uname_obj)},
    {MP_ROM_QSTR(MP_QSTR_urandom), MP_ROM_PTR(&mod_os_urandom_obj)},
    {MP_ROM_QSTR(MP_QSTR_listdir), MP_ROM_PTR(&mod_os_listdir_obj)},
    {MP_ROM_QSTR(MP_QSTR_ilistdir), MP_ROM_PTR(&mod_os_ilistdir_obj)},
    {MP_ROM_QSTR(MP_QSTR_mkdir), MP_ROM_PTR(&mod_os_mkdir_obj)},
    {MP_ROM_QSTR(MP_QSTR_rmdir), MP_ROM_PTR(&mod_os_rmdir_obj)},
    {MP_ROM_QSTR(MP_QSTR_chdir), MP_ROM_PTR(&mod_os_chdir_obj)},
    {MP_ROM_QSTR(MP_QSTR_getcwd), MP_ROM_PTR(&mod_os_getcwd_obj)},
    {MP_ROM_QSTR(MP_QSTR_remove), MP_ROM_PTR(&mod_os_remove_obj)},
    {MP_ROM_QSTR(MP_QSTR_rename), MP_ROM_PTR(&mod_os_rename_obj)},
    {MP_ROM_QSTR(MP_QSTR_stat), MP_ROM_PTR(&mod_os_stat_obj)},
    {MP_ROM_QSTR(MP_QSTR_statvfs), MP_ROM_PTR(&mod_os_statvfs_obj)},
    {MP_ROM_QSTR(MP_QSTR_sync), MP_ROM_PTR(&mod_os_sync_obj)},
};
static MP_DEFINE_CONST_DICT(mp_module_os_globals, mp_module_os_globals_table);

const mp_obj_module_t mp_module_os = {
    .base    = {&mp_type_module},
    .globals = (mp_obj_dict_t *)&mp_module_os_globals,
};

MP_REGISTER_MODULE(MP_QSTR_os, mp_module_os);
