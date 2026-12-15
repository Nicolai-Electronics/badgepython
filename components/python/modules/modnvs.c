/*
 * "nvs" MicroPython module: ESP-IDF's non-volatile storage (nvs.h), on the
 * device's own NVS partition. (Not to be confused with the radio
 * co-processor's NVS in the radio module.)
 *
 * Functions keep their C names without the "nvs_" prefix: nvs_open() is
 * nvs.open(), and the functions that take an nvs_handle_t are methods of the
 * nvs.Handle it returns (nvs_set_u8(handle, ...) is handle.set_u8(...)).
 * Constants drop the "NVS_" prefix (NVS_READWRITE is nvs.READWRITE,
 * NVS_TYPE_U8 is nvs.TYPE_U8). Errors raise OSError with the ESP-IDF error
 * name, e.g. ESP_ERR_NVS_NOT_FOUND for a missing key.
 *
 * nvs_flash_init()/nvs_flash_erase() (nvs_flash.h) aren't bound: the
 * firmware initialises NVS at boot, and the partition also holds system
 * settings such as the stored WiFi networks.
 */

#include <string.h>

#include "py/obj.h"
#include "py/objstr.h"
#include "py/runtime.h"

#include "esp_err.h"
#include "esp_idf_version.h"
#include "nvs.h"

static void mod_nvs_check_err(esp_err_t err) {
    if (err != ESP_OK) {
        mp_raise_msg_varg(&mp_type_OSError, MP_ERROR_TEXT("nvs error %d (%s)"), (int)err, esp_err_to_name(err));
    }
}

// Names (keys, namespaces, partitions) as C strings, with their length
// checked against what NVS allows.
static const char *mod_nvs_get_name(mp_obj_t name_in, const char *what) {
    size_t      len;
    const char *name = mp_obj_str_get_data(name_in, &len);
    if (len == 0 || len >= NVS_KEY_NAME_MAX_SIZE) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("%s must be 1..%d characters"), what,
                          NVS_KEY_NAME_MAX_SIZE - 1);
    }
    return name;
}

static const char *mod_nvs_get_partition(mp_obj_t part_in) {
    return part_in == mp_const_none ? NULL : mp_obj_str_get_str(part_in);
}

// A list of (namespace, key, type) tuples from an entry iterator (which is
// released). nvs_entry_find*() report "no entries" as ESP_ERR_NVS_NOT_FOUND.
static mp_obj_t mod_nvs_entries(esp_err_t err, nvs_iterator_t iterator) {
    mp_obj_t list = mp_obj_new_list(0, NULL);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return list;
    }
    mod_nvs_check_err(err);
    while (err == ESP_OK) {
        nvs_entry_info_t info;
        nvs_entry_info(iterator, &info);
        mp_obj_t item[3] = {
            mp_obj_new_str_from_cstr(info.namespace_name),
            mp_obj_new_str_from_cstr(info.key),
            MP_OBJ_NEW_SMALL_INT(info.type),
        };
        mp_obj_list_append(list, mp_obj_new_tuple(3, item));
        err = nvs_entry_next(&iterator);
    }
    nvs_release_iterator(iterator);
    return list;
}

/******************************************************************************/
// nvs.Handle

typedef struct _mod_nvs_handle_obj_t {
    mp_obj_base_t base;
    nvs_handle_t  handle;
    bool          open;
} mod_nvs_handle_obj_t;

extern const mp_obj_type_t mod_nvs_handle_type;

static nvs_handle_t mod_nvs_handle_get(mp_obj_t self_in) {
    mod_nvs_handle_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (!self->open) {
        mp_raise_ValueError(MP_ERROR_TEXT("NVS handle is closed"));
    }
    return self->handle;
}

static mp_obj_t mod_nvs_handle_new(nvs_handle_t handle) {
    mod_nvs_handle_obj_t *self = mp_obj_malloc_with_finaliser(mod_nvs_handle_obj_t, &mod_nvs_handle_type);
    self->handle               = handle;
    self->open                 = true;
    return MP_OBJ_FROM_PTR(self);
}

// Handle.close(): also called by the finaliser and at the end of a with
// block.
static mp_obj_t mod_nvs_handle_close(mp_obj_t self_in) {
    mod_nvs_handle_obj_t *self = MP_OBJ_TO_PTR(self_in);
    if (self->open) {
        nvs_close(self->handle);
        self->open = false;
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_nvs_handle_close_obj, mod_nvs_handle_close);

static mp_obj_t mod_nvs_handle_exit(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    return mod_nvs_handle_close(args[0]);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_nvs_handle_exit_obj, 4, 4, mod_nvs_handle_exit);

// Integer setters and getters: set_<type>(key, value), get_<type>(key).
#define MOD_NVS_INT_FUNS(name, ctype, to_obj)                                                     \
    static mp_obj_t mod_nvs_handle_set_##name(mp_obj_t self_in, mp_obj_t key_in, mp_obj_t value_in) { \
        nvs_handle_t handle = mod_nvs_handle_get(self_in);                                         \
        const char  *key    = mod_nvs_get_name(key_in, "key");                                     \
        mod_nvs_check_err(nvs_set_##name(handle, key, (ctype)mp_obj_get_ll(value_in)));             \
        return mp_const_none;                                                                      \
    }                                                                                              \
    static MP_DEFINE_CONST_FUN_OBJ_3(mod_nvs_handle_set_##name##_obj, mod_nvs_handle_set_##name);  \
    static mp_obj_t mod_nvs_handle_get_##name(mp_obj_t self_in, mp_obj_t key_in) {                 \
        nvs_handle_t handle = mod_nvs_handle_get(self_in);                                         \
        const char  *key    = mod_nvs_get_name(key_in, "key");                                     \
        ctype        value  = 0;                                                                   \
        mod_nvs_check_err(nvs_get_##name(handle, key, &value));                                    \
        return to_obj(value);                                                                      \
    }                                                                                              \
    static MP_DEFINE_CONST_FUN_OBJ_2(mod_nvs_handle_get_##name##_obj, mod_nvs_handle_get_##name);

MOD_NVS_INT_FUNS(i8, int8_t, mp_obj_new_int)
MOD_NVS_INT_FUNS(u8, uint8_t, mp_obj_new_int_from_uint)
MOD_NVS_INT_FUNS(i16, int16_t, mp_obj_new_int)
MOD_NVS_INT_FUNS(u16, uint16_t, mp_obj_new_int_from_uint)
MOD_NVS_INT_FUNS(i32, int32_t, mp_obj_new_int)
MOD_NVS_INT_FUNS(u32, uint32_t, mp_obj_new_int_from_uint)
MOD_NVS_INT_FUNS(i64, int64_t, mp_obj_new_int_from_ll)
MOD_NVS_INT_FUNS(u64, uint64_t, mp_obj_new_int_from_ull)

// Handle.set_str(key, value)
static mp_obj_t mod_nvs_handle_set_str(mp_obj_t self_in, mp_obj_t key_in, mp_obj_t value_in) {
    nvs_handle_t handle = mod_nvs_handle_get(self_in);
    const char  *key    = mod_nvs_get_name(key_in, "key");
    mod_nvs_check_err(nvs_set_str(handle, key, mp_obj_str_get_str(value_in)));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_3(mod_nvs_handle_set_str_obj, mod_nvs_handle_set_str);

// Handle.get_str(key) -> str
static mp_obj_t mod_nvs_handle_get_str(mp_obj_t self_in, mp_obj_t key_in) {
    nvs_handle_t handle = mod_nvs_handle_get(self_in);
    const char  *key    = mod_nvs_get_name(key_in, "key");
    size_t       length = 0;
    mod_nvs_check_err(nvs_get_str(handle, key, NULL, &length));  // length includes the NUL
    vstr_t vstr;
    vstr_init_len(&vstr, length);
    mod_nvs_check_err(nvs_get_str(handle, key, vstr.buf, &length));
    vstr.len = length > 0 ? length - 1 : 0;
    return mp_obj_new_str_from_vstr(&vstr);
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_nvs_handle_get_str_obj, mod_nvs_handle_get_str);

// Handle.set_blob(key, value): value is bytes or anything with the buffer
// protocol.
static mp_obj_t mod_nvs_handle_set_blob(mp_obj_t self_in, mp_obj_t key_in, mp_obj_t value_in) {
    nvs_handle_t     handle = mod_nvs_handle_get(self_in);
    const char      *key    = mod_nvs_get_name(key_in, "key");
    mp_buffer_info_t data;
    mp_get_buffer_raise(value_in, &data, MP_BUFFER_READ);
    mod_nvs_check_err(nvs_set_blob(handle, key, data.buf, data.len));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_3(mod_nvs_handle_set_blob_obj, mod_nvs_handle_set_blob);

// Handle.get_blob(key) -> bytes
static mp_obj_t mod_nvs_handle_get_blob(mp_obj_t self_in, mp_obj_t key_in) {
    nvs_handle_t handle = mod_nvs_handle_get(self_in);
    const char  *key    = mod_nvs_get_name(key_in, "key");
    size_t       length = 0;
    mod_nvs_check_err(nvs_get_blob(handle, key, NULL, &length));
    vstr_t vstr;
    vstr_init_len(&vstr, length);
    mod_nvs_check_err(nvs_get_blob(handle, key, vstr.buf, &length));
    vstr.len = length;
    return mp_obj_new_bytes_from_vstr(&vstr);
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_nvs_handle_get_blob_obj, mod_nvs_handle_get_blob);

// Handle.find_key(key) -> type (one of the TYPE_* constants)
static mp_obj_t mod_nvs_handle_find_key(mp_obj_t self_in, mp_obj_t key_in) {
    nvs_handle_t handle = mod_nvs_handle_get(self_in);
    nvs_type_t   type   = NVS_TYPE_ANY;
    mod_nvs_check_err(nvs_find_key(handle, mod_nvs_get_name(key_in, "key"), &type));
    return MP_OBJ_NEW_SMALL_INT(type);
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_nvs_handle_find_key_obj, mod_nvs_handle_find_key);

// Handle.erase_key(key)
static mp_obj_t mod_nvs_handle_erase_key(mp_obj_t self_in, mp_obj_t key_in) {
    nvs_handle_t handle = mod_nvs_handle_get(self_in);
    mod_nvs_check_err(nvs_erase_key(handle, mod_nvs_get_name(key_in, "key")));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_nvs_handle_erase_key_obj, mod_nvs_handle_erase_key);

// Handle.erase_all(): erases every key in the handle's namespace.
static mp_obj_t mod_nvs_handle_erase_all(mp_obj_t self_in) {
    mod_nvs_check_err(nvs_erase_all(mod_nvs_handle_get(self_in)));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_nvs_handle_erase_all_obj, mod_nvs_handle_erase_all);

// Handle.purge_all(): like erase_all(), and also wipes the erased data from
// flash (needs a handle opened with READWRITE_PURGE; ESP-IDF 6 and later).
static mp_obj_t mod_nvs_handle_purge_all(mp_obj_t self_in) {
    nvs_handle_t handle = mod_nvs_handle_get(self_in);
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
    mod_nvs_check_err(nvs_purge_all(handle));
#else
    (void)handle;
    mod_nvs_check_err(ESP_ERR_NOT_SUPPORTED);
#endif
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_nvs_handle_purge_all_obj, mod_nvs_handle_purge_all);

// Handle.commit(): writes pending changes to flash.
static mp_obj_t mod_nvs_handle_commit(mp_obj_t self_in) {
    mod_nvs_check_err(nvs_commit(mod_nvs_handle_get(self_in)));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_nvs_handle_commit_obj, mod_nvs_handle_commit);

// Handle.get_used_entry_count() -> int
static mp_obj_t mod_nvs_handle_get_used_entry_count(mp_obj_t self_in) {
    size_t count = 0;
    mod_nvs_check_err(nvs_get_used_entry_count(mod_nvs_handle_get(self_in), &count));
    return mp_obj_new_int_from_uint(count);
}
static MP_DEFINE_CONST_FUN_OBJ_1(mod_nvs_handle_get_used_entry_count_obj, mod_nvs_handle_get_used_entry_count);

// Handle.entry_find(type=TYPE_ANY) -> [(namespace, key, type), ...]
// (nvs_entry_find_in_handle(): the entries in this handle's namespace)
static mp_obj_t mod_nvs_handle_entry_find(size_t n_args, const mp_obj_t *args) {
    nvs_handle_t   handle   = mod_nvs_handle_get(args[0]);
    nvs_type_t     type     = n_args > 1 ? (nvs_type_t)mp_obj_get_int(args[1]) : NVS_TYPE_ANY;
    nvs_iterator_t iterator = NULL;
    esp_err_t      err      = nvs_entry_find_in_handle(handle, type, &iterator);
    return mod_nvs_entries(err, iterator);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_nvs_handle_entry_find_obj, 1, 2, mod_nvs_handle_entry_find);

static const mp_rom_map_elem_t mod_nvs_handle_locals_table[] = {
    {MP_ROM_QSTR(MP_QSTR_set_i8), MP_ROM_PTR(&mod_nvs_handle_set_i8_obj)},
    {MP_ROM_QSTR(MP_QSTR_set_u8), MP_ROM_PTR(&mod_nvs_handle_set_u8_obj)},
    {MP_ROM_QSTR(MP_QSTR_set_i16), MP_ROM_PTR(&mod_nvs_handle_set_i16_obj)},
    {MP_ROM_QSTR(MP_QSTR_set_u16), MP_ROM_PTR(&mod_nvs_handle_set_u16_obj)},
    {MP_ROM_QSTR(MP_QSTR_set_i32), MP_ROM_PTR(&mod_nvs_handle_set_i32_obj)},
    {MP_ROM_QSTR(MP_QSTR_set_u32), MP_ROM_PTR(&mod_nvs_handle_set_u32_obj)},
    {MP_ROM_QSTR(MP_QSTR_set_i64), MP_ROM_PTR(&mod_nvs_handle_set_i64_obj)},
    {MP_ROM_QSTR(MP_QSTR_set_u64), MP_ROM_PTR(&mod_nvs_handle_set_u64_obj)},
    {MP_ROM_QSTR(MP_QSTR_set_str), MP_ROM_PTR(&mod_nvs_handle_set_str_obj)},
    {MP_ROM_QSTR(MP_QSTR_set_blob), MP_ROM_PTR(&mod_nvs_handle_set_blob_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_i8), MP_ROM_PTR(&mod_nvs_handle_get_i8_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_u8), MP_ROM_PTR(&mod_nvs_handle_get_u8_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_i16), MP_ROM_PTR(&mod_nvs_handle_get_i16_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_u16), MP_ROM_PTR(&mod_nvs_handle_get_u16_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_i32), MP_ROM_PTR(&mod_nvs_handle_get_i32_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_u32), MP_ROM_PTR(&mod_nvs_handle_get_u32_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_i64), MP_ROM_PTR(&mod_nvs_handle_get_i64_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_u64), MP_ROM_PTR(&mod_nvs_handle_get_u64_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_str), MP_ROM_PTR(&mod_nvs_handle_get_str_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_blob), MP_ROM_PTR(&mod_nvs_handle_get_blob_obj)},
    {MP_ROM_QSTR(MP_QSTR_find_key), MP_ROM_PTR(&mod_nvs_handle_find_key_obj)},
    {MP_ROM_QSTR(MP_QSTR_erase_key), MP_ROM_PTR(&mod_nvs_handle_erase_key_obj)},
    {MP_ROM_QSTR(MP_QSTR_erase_all), MP_ROM_PTR(&mod_nvs_handle_erase_all_obj)},
    {MP_ROM_QSTR(MP_QSTR_purge_all), MP_ROM_PTR(&mod_nvs_handle_purge_all_obj)},
    {MP_ROM_QSTR(MP_QSTR_commit), MP_ROM_PTR(&mod_nvs_handle_commit_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_used_entry_count), MP_ROM_PTR(&mod_nvs_handle_get_used_entry_count_obj)},
    {MP_ROM_QSTR(MP_QSTR_entry_find), MP_ROM_PTR(&mod_nvs_handle_entry_find_obj)},
    {MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&mod_nvs_handle_close_obj)},
    {MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&mod_nvs_handle_close_obj)},
    {MP_ROM_QSTR(MP_QSTR___enter__), MP_ROM_PTR(&mp_identity_obj)},
    {MP_ROM_QSTR(MP_QSTR___exit__), MP_ROM_PTR(&mod_nvs_handle_exit_obj)},
};
static MP_DEFINE_CONST_DICT(mod_nvs_handle_locals, mod_nvs_handle_locals_table);

MP_DEFINE_CONST_OBJ_TYPE(
    mod_nvs_handle_type,
    MP_QSTR_Handle,
    MP_TYPE_FLAG_NONE,
    locals_dict, &mod_nvs_handle_locals
    );

/******************************************************************************/
// Module functions

static nvs_open_mode_t mod_nvs_get_mode(mp_obj_t mode_in) {
    mp_int_t mode = mp_obj_get_int(mode_in);
    if (mode != NVS_READONLY && mode != NVS_READWRITE
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
        && mode != NVS_READWRITE_PURGE
#endif
    ) {
        mp_raise_ValueError(MP_ERROR_TEXT("invalid open mode"));
    }
    return (nvs_open_mode_t)mode;
}

// nvs.open(namespace, open_mode) -> Handle
static mp_obj_t mod_nvs_open(mp_obj_t namespace_in, mp_obj_t mode_in) {
    nvs_handle_t handle;
    mod_nvs_check_err(nvs_open(mod_nvs_get_name(namespace_in, "namespace"), mod_nvs_get_mode(mode_in), &handle));
    return mod_nvs_handle_new(handle);
}
static MP_DEFINE_CONST_FUN_OBJ_2(mod_nvs_open_obj, mod_nvs_open);

// nvs.open_from_partition(part_name, namespace, open_mode) -> Handle
static mp_obj_t mod_nvs_open_from_partition(mp_obj_t part_in, mp_obj_t namespace_in, mp_obj_t mode_in) {
    nvs_handle_t handle;
    mod_nvs_check_err(nvs_open_from_partition(mp_obj_str_get_str(part_in), mod_nvs_get_name(namespace_in, "namespace"),
                                              mod_nvs_get_mode(mode_in), &handle));
    return mod_nvs_handle_new(handle);
}
static MP_DEFINE_CONST_FUN_OBJ_3(mod_nvs_open_from_partition_obj, mod_nvs_open_from_partition);

// nvs.entry_find(part_name=None, namespace=None, type=TYPE_ANY)
//   -> [(namespace, key, type), ...]
static mp_obj_t mod_nvs_entry_find(size_t n_args, const mp_obj_t *args) {
    const char *part_name      = n_args > 0 ? mod_nvs_get_partition(args[0]) : NULL;
    const char *namespace_name = n_args > 1 && args[1] != mp_const_none ? mod_nvs_get_name(args[1], "namespace") : NULL;
    nvs_type_t  type           = n_args > 2 ? (nvs_type_t)mp_obj_get_int(args[2]) : NVS_TYPE_ANY;
    nvs_iterator_t iterator    = NULL;
    esp_err_t      err = nvs_entry_find(part_name ? part_name : NVS_DEFAULT_PART_NAME, namespace_name, type, &iterator);
    return mod_nvs_entries(err, iterator);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_nvs_entry_find_obj, 0, 3, mod_nvs_entry_find);

// nvs.get_stats(part_name=None) -> dict
static mp_obj_t mod_nvs_get_stats(size_t n_args, const mp_obj_t *args) {
    nvs_stats_t stats;
    mod_nvs_check_err(nvs_get_stats(n_args > 0 ? mod_nvs_get_partition(args[0]) : NULL, &stats));
    mp_obj_t dict = mp_obj_new_dict(5);
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_used_entries), mp_obj_new_int_from_uint(stats.used_entries));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_free_entries), mp_obj_new_int_from_uint(stats.free_entries));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_available_entries),
                      mp_obj_new_int_from_uint(stats.available_entries));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_total_entries), mp_obj_new_int_from_uint(stats.total_entries));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_namespace_count), mp_obj_new_int_from_uint(stats.namespace_count));
    return dict;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_nvs_get_stats_obj, 0, 1, mod_nvs_get_stats);

static const mp_rom_map_elem_t mp_module_nvs_globals_table[] = {
    {MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_nvs)},
    {MP_ROM_QSTR(MP_QSTR_Handle), MP_ROM_PTR(&mod_nvs_handle_type)},
    {MP_ROM_QSTR(MP_QSTR_open), MP_ROM_PTR(&mod_nvs_open_obj)},
    {MP_ROM_QSTR(MP_QSTR_open_from_partition), MP_ROM_PTR(&mod_nvs_open_from_partition_obj)},
    {MP_ROM_QSTR(MP_QSTR_entry_find), MP_ROM_PTR(&mod_nvs_entry_find_obj)},
    {MP_ROM_QSTR(MP_QSTR_get_stats), MP_ROM_PTR(&mod_nvs_get_stats_obj)},

    {MP_ROM_QSTR(MP_QSTR_READONLY), MP_ROM_INT(NVS_READONLY)},
    {MP_ROM_QSTR(MP_QSTR_READWRITE), MP_ROM_INT(NVS_READWRITE)},
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(6, 0, 0)
    {MP_ROM_QSTR(MP_QSTR_READWRITE_PURGE), MP_ROM_INT(NVS_READWRITE_PURGE)},
#endif
    {MP_ROM_QSTR(MP_QSTR_TYPE_U8), MP_ROM_INT(NVS_TYPE_U8)},
    {MP_ROM_QSTR(MP_QSTR_TYPE_I8), MP_ROM_INT(NVS_TYPE_I8)},
    {MP_ROM_QSTR(MP_QSTR_TYPE_U16), MP_ROM_INT(NVS_TYPE_U16)},
    {MP_ROM_QSTR(MP_QSTR_TYPE_I16), MP_ROM_INT(NVS_TYPE_I16)},
    {MP_ROM_QSTR(MP_QSTR_TYPE_U32), MP_ROM_INT(NVS_TYPE_U32)},
    {MP_ROM_QSTR(MP_QSTR_TYPE_I32), MP_ROM_INT(NVS_TYPE_I32)},
    {MP_ROM_QSTR(MP_QSTR_TYPE_U64), MP_ROM_INT(NVS_TYPE_U64)},
    {MP_ROM_QSTR(MP_QSTR_TYPE_I64), MP_ROM_INT(NVS_TYPE_I64)},
    {MP_ROM_QSTR(MP_QSTR_TYPE_STR), MP_ROM_INT(NVS_TYPE_STR)},
    {MP_ROM_QSTR(MP_QSTR_TYPE_BLOB), MP_ROM_INT(NVS_TYPE_BLOB)},
    {MP_ROM_QSTR(MP_QSTR_TYPE_ANY), MP_ROM_INT(NVS_TYPE_ANY)},
    {MP_ROM_QSTR(MP_QSTR_DEFAULT_PART_NAME), MP_ROM_QSTR(MP_QSTR_nvs)},
    {MP_ROM_QSTR(MP_QSTR_KEY_NAME_MAX_SIZE), MP_ROM_INT(NVS_KEY_NAME_MAX_SIZE)},
};
static MP_DEFINE_CONST_DICT(mp_module_nvs_globals, mp_module_nvs_globals_table);

const mp_obj_module_t mp_module_nvs = {
    .base    = {&mp_type_module},
    .globals = (mp_obj_dict_t *)&mp_module_nvs_globals,
};

MP_REGISTER_MODULE(MP_QSTR_nvs, mp_module_nvs);
