/*
 * "radio" module, part 2: bindings for the radio co-processor's system and
 * IR services (components/radio_protocol: radio_system_protocol_client.h
 * and radio_ir_protocol_client.h).
 *
 * The functions are added to the `radio` module table in modradio.c and are
 * named radio.system_<function> and radio.ir_<function>. The clients'
 * init functions are not bound: main/main.c calls them once at boot. On
 * boards whose radio isn't reached through esp-hosted, every function
 * raises OSError(ESP_ERR_NOT_SUPPORTED).
 */

#include <stdbool.h>
#include <string.h>

#include "py/obj.h"
#include "py/objstr.h"
#include "py/runtime.h"

#include "esp_err.h"
#include "modradio.h"
#include "radio_ir_protocol_client.h"
#include "radio_system_protocol_client.h"

// Maximum size of an NVS value message (the clients' packet buffers are 512
// bytes, including the 8-byte protocol header).
#define MOD_RADIO_NVS_VALUE_MAX (512 - sizeof(radio_system_protocol_header_t))

// Maximum number of entries one NVS list response can carry.
#define MOD_RADIO_NVS_LIST_MAX \
    ((512 - sizeof(radio_system_protocol_header_t) - sizeof(uint32_t)) / sizeof(radio_system_protocol_nvs_entry_t))

static void mod_radio_check_err(esp_err_t err) {
    if (err != ESP_OK) {
        mp_raise_msg_varg(&mp_type_OSError, MP_ERROR_TEXT("radio error %d (%s)"), (int)err, esp_err_to_name(err));
    }
}

// A str from a fixed-size char array that may or may not be NUL-terminated.
static mp_obj_t mod_radio_str_from_field(const char *field, size_t size) {
    return mp_obj_new_str(field, strnlen(field, size));
}

// Copies a Python str into a fixed-size key/namespace field (NUL-terminated).
static void mod_radio_get_name(mp_obj_t name_in, char *out, size_t size, const char *what) {
    size_t      len;
    const char *name = mp_obj_str_get_data(name_in, &len);
    if (len >= size) {
        mp_raise_msg_varg(&mp_type_ValueError, MP_ERROR_TEXT("%s is longer than %d characters"), what,
                          (int)size - 1);
    }
    memcpy(out, name, len);
    out[len] = '\0';
}

static radio_system_protocol_nvs_value_type_t mod_radio_get_nvs_type(mp_obj_t type_in) {
    mp_int_t type = mp_obj_get_int(type_in);
    if (type < RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT8 || type > RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_ANY) {
        mp_raise_ValueError(MP_ERROR_TEXT("invalid NVS value type"));
    }
    return (radio_system_protocol_nvs_value_type_t)type;
}

/******************************************************************************/
// System service

// radio.system_get_information() -> dict
static mp_obj_t mod_radio_system_get_information(void) {
    radio_system_protocol_information_t info;
    memset(&info, 0, sizeof(info));
    mod_radio_check_err(radio_system_protocol_get_information(&info));
    mp_obj_t dict = mp_obj_new_dict(8);
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_firmware_name),
                      mod_radio_str_from_field(info.firmware_name, sizeof(info.firmware_name)));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_firmware_version),
                      mod_radio_str_from_field(info.firmware_version, sizeof(info.firmware_version)));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_firmware_build_date),
                      mod_radio_str_from_field(info.firmware_build_date, sizeof(info.firmware_build_date)));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_firmware_build_time),
                      mod_radio_str_from_field(info.firmware_build_time, sizeof(info.firmware_build_time)));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_firmware_idf_version),
                      mod_radio_str_from_field(info.firmware_idf_version, sizeof(info.firmware_idf_version)));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_firmware_sha256),
                      mp_obj_new_bytes((const byte *)info.firmware_sha256, sizeof(info.firmware_sha256)));
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_board_revision), MP_OBJ_NEW_SMALL_INT(info.board_revision));
    // An unset country code reads as 0xFF bytes: report that as "".
    bool country_set = true;
    for (size_t i = 0; i < sizeof(info.country_code); i++) {
        if (info.country_code[i] < 0x20 || info.country_code[i] > 0x7e) {
            country_set = false;
        }
    }
    mp_obj_dict_store(dict, MP_OBJ_NEW_QSTR(MP_QSTR_country_code),
                      country_set ? mp_obj_new_str(info.country_code, sizeof(info.country_code))
                                  : MP_OBJ_NEW_QSTR(MP_QSTR_));
    return dict;
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_radio_system_get_information_obj, mod_radio_system_get_information);

// radio.system_set_configuration(board_revision, country_code)
static mp_obj_t mod_radio_system_set_configuration(mp_obj_t board_revision_in, mp_obj_t country_code_in) {
    radio_system_protocol_configuration_t configuration;
    memset(&configuration, 0, sizeof(configuration));
    mp_int_t board_revision = mp_obj_get_int(board_revision_in);
    if (board_revision < 0 || board_revision > 255) {
        mp_raise_ValueError(MP_ERROR_TEXT("board_revision must be 0..255"));
    }
    size_t      len;
    const char *country_code = mp_obj_str_get_data(country_code_in, &len);
    if (len != sizeof(configuration.country_code)) {
        mp_raise_ValueError(MP_ERROR_TEXT("country_code must be 2 characters"));
    }
    configuration.board_revision = (uint8_t)board_revision;
    memcpy(configuration.country_code, country_code, sizeof(configuration.country_code));
    mod_radio_check_err(radio_system_protocol_set_configuration(&configuration));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_2(mod_radio_system_set_configuration_obj, mod_radio_system_set_configuration);

// radio.system_nvs_list(namespace, key_filter="", type=SYSTEM_NVS_TYPE_ANY,
//                       offset=0) -> [(key, type), ...]
//
// Returns at most one response's worth of entries; pass a larger offset to
// get the next ones.
static mp_obj_t mod_radio_system_nvs_list(size_t n_args, const mp_obj_t *args) {
    char namespace_name[RADIO_SYSTEM_PROTOCOL_NVS_MAX_KEY_LENGTH];
    char key_filter[RADIO_SYSTEM_PROTOCOL_NVS_MAX_KEY_LENGTH] = {0};
    mod_radio_get_name(args[0], namespace_name, sizeof(namespace_name), "namespace");
    if (n_args > 1) {
        mod_radio_get_name(args[1], key_filter, sizeof(key_filter), "key_filter");
    }
    radio_system_protocol_nvs_value_type_t type =
        n_args > 2 ? mod_radio_get_nvs_type(args[2]) : RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_ANY;
    mp_int_t offset = n_args > 3 ? mp_obj_get_int(args[3]) : 0;
    if (offset < 0) {
        mp_raise_ValueError(MP_ERROR_TEXT("offset must be >= 0"));
    }

    radio_system_protocol_nvs_entry_t entries[MOD_RADIO_NVS_LIST_MAX];
    uint32_t                          count = 0;
    mod_radio_check_err(radio_system_protocol_nvs_list(namespace_name, key_filter, type, (uint32_t)offset, entries,
                                                       MOD_RADIO_NVS_LIST_MAX, &count));
    mp_obj_t list = mp_obj_new_list(0, NULL);
    for (uint32_t i = 0; i < count; i++) {
        mp_obj_t item[2] = {
            mod_radio_str_from_field(entries[i].key, sizeof(entries[i].key)),
            MP_OBJ_NEW_SMALL_INT(entries[i].type),
        };
        mp_obj_list_append(list, mp_obj_new_tuple(2, item));
    }
    return list;
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_radio_system_nvs_list_obj, 1, 4, mod_radio_system_nvs_list);

// radio.system_nvs_read(namespace, key, type) -> int, str or bytes
//
// The radio needs the value's actual type (it rejects SYSTEM_NVS_TYPE_ANY).
static mp_obj_t mod_radio_system_nvs_read(mp_obj_t namespace_in, mp_obj_t key_in, mp_obj_t type_in) {
    char namespace_name[RADIO_SYSTEM_PROTOCOL_NVS_MAX_KEY_LENGTH];
    char key[RADIO_SYSTEM_PROTOCOL_NVS_MAX_KEY_LENGTH];
    mod_radio_get_name(namespace_in, namespace_name, sizeof(namespace_name), "namespace");
    mod_radio_get_name(key_in, key, sizeof(key), "key");
    radio_system_protocol_nvs_value_type_t type = mod_radio_get_nvs_type(type_in);

    // Room for the largest response; the value is right after the fixed part.
    union {
        radio_system_protocol_nvs_value_t value;
        uint8_t                           raw[MOD_RADIO_NVS_VALUE_MAX + 1];
    } buf;
    memset(&buf, 0, sizeof(buf));
    mod_radio_check_err(radio_system_protocol_nvs_read(namespace_name, key, type, &buf.value, MOD_RADIO_NVS_VALUE_MAX));
    radio_system_protocol_nvs_value_t *value = &buf.value;

    // With SYSTEM_NVS_TYPE_ANY, the response says what the type is.
    switch (value->location.entry.type) {
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT8: return mp_obj_new_int_from_uint(value->value_u8);
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT8: return mp_obj_new_int(value->value_i8);
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT16: return mp_obj_new_int_from_uint(value->value_u16);
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT16: return mp_obj_new_int(value->value_i16);
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT32: return mp_obj_new_int_from_uint(value->value_u32);
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT32: return mp_obj_new_int(value->value_i32);
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT64: return mp_obj_new_int_from_ull(value->value_u64);
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT64: return mp_obj_new_int_from_ll(value->value_i64);
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_STRING:
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_BLOB: {
            size_t max_len = MOD_RADIO_NVS_VALUE_MAX - offsetof(radio_system_protocol_nvs_value_t, value_blob);
            size_t len     = value->value_length < max_len ? value->value_length : max_len;
            if (value->location.entry.type == RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_BLOB) {
                return mp_obj_new_bytes(value->value_blob, len);
            }
            // Strings may or may not include their terminating NUL.
            return mp_obj_new_str(value->value_string, strnlen(value->value_string, len));
        }
        default:
            mp_raise_msg_varg(&mp_type_OSError, MP_ERROR_TEXT("unknown NVS value type %d"),
                              (int)value->location.entry.type);
    }
}
MP_DEFINE_CONST_FUN_OBJ_3(mod_radio_system_nvs_read_obj, mod_radio_system_nvs_read);

// radio.system_nvs_write(namespace, key, type, value)
//
// value is an int for the integer types, a str for SYSTEM_NVS_TYPE_STRING
// and bytes (or anything with the buffer protocol) for SYSTEM_NVS_TYPE_BLOB.
static mp_obj_t mod_radio_system_nvs_write(size_t n_args, const mp_obj_t *args) {
    (void)n_args;
    union {
        radio_system_protocol_nvs_value_t value;
        uint8_t                           raw[MOD_RADIO_NVS_VALUE_MAX];
    } buf;
    memset(&buf, 0, sizeof(buf));
    radio_system_protocol_nvs_value_t *value = &buf.value;
    mod_radio_get_name(args[0], value->location.namespace_name, sizeof(value->location.namespace_name),
                       "namespace");
    mod_radio_get_name(args[1], value->location.entry.key, sizeof(value->location.entry.key), "key");
    radio_system_protocol_nvs_value_type_t type = mod_radio_get_nvs_type(args[2]);
    value->location.entry.type                  = type;
    size_t value_size                           = sizeof(radio_system_protocol_nvs_value_t);

    switch (type) {
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT8:
            value->value_u8     = (uint8_t)mp_obj_get_int(args[3]);
            value->value_length = sizeof(uint8_t);
            break;
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT8:
            value->value_i8     = (int8_t)mp_obj_get_int(args[3]);
            value->value_length = sizeof(int8_t);
            break;
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT16:
            value->value_u16    = (uint16_t)mp_obj_get_int(args[3]);
            value->value_length = sizeof(uint16_t);
            break;
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT16:
            value->value_i16    = (int16_t)mp_obj_get_int(args[3]);
            value->value_length = sizeof(int16_t);
            break;
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT32:
            value->value_u32    = (uint32_t)mp_obj_get_int_truncated(args[3]);
            value->value_length = sizeof(uint32_t);
            break;
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT32:
            value->value_i32    = (int32_t)mp_obj_get_int(args[3]);
            value->value_length = sizeof(int32_t);
            break;
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_UINT64:
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_INT64: {
            long long v = mp_obj_get_ll(args[3]);
            memcpy(&value->value_u64, &v, sizeof(v));
            value->value_length = sizeof(uint64_t);
            break;
        }
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_STRING:
        case RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_BLOB: {
            mp_buffer_info_t data;
            if (type == RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_STRING) {
                data.buf = (void *)mp_obj_str_get_data(args[3], &data.len);
            } else {
                mp_get_buffer_raise(args[3], &data, MP_BUFFER_READ);
            }
            // The data starts where the value union starts (value_blob), but
            // the message is sized as the whole fixed struct plus the data
            // length. Strings get a terminating NUL after the data (not
            // counted in value_length), in case the radio treats the value
            // as a C string.
            size_t nul = type == RADIO_SYSTEM_PROTOCOL_NVS_VALUE_TYPE_STRING ? 1 : 0;
            value_size = sizeof(radio_system_protocol_nvs_value_t) + data.len + nul;
            if (value_size > MOD_RADIO_NVS_VALUE_MAX) {
                mp_raise_ValueError(MP_ERROR_TEXT("value too large"));
            }
            memcpy(value->value_blob, data.buf, data.len);
            value->value_length = data.len;
            break;
        }
        default:
            mp_raise_ValueError(MP_ERROR_TEXT("a value type is required, not SYSTEM_NVS_TYPE_ANY"));
    }
    mod_radio_check_err(radio_system_protocol_nvs_write(value, value_size));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(mod_radio_system_nvs_write_obj, 4, 4, mod_radio_system_nvs_write);

// radio.system_nvs_delete(namespace, key, type)
//
// The radio needs the value's actual type (it rejects SYSTEM_NVS_TYPE_ANY).
static mp_obj_t mod_radio_system_nvs_delete(mp_obj_t namespace_in, mp_obj_t key_in, mp_obj_t type_in) {
    char namespace_name[RADIO_SYSTEM_PROTOCOL_NVS_MAX_KEY_LENGTH];
    char key[RADIO_SYSTEM_PROTOCOL_NVS_MAX_KEY_LENGTH];
    mod_radio_get_name(namespace_in, namespace_name, sizeof(namespace_name), "namespace");
    mod_radio_get_name(key_in, key, sizeof(key), "key");
    mod_radio_check_err(radio_system_protocol_nvs_delete(namespace_name, key, mod_radio_get_nvs_type(type_in)));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_3(mod_radio_system_nvs_delete_obj, mod_radio_system_nvs_delete);

/******************************************************************************/
// IR service

// radio.ir_get_supported() -> bool
//
// True if the radio firmware has the IR service, False if it rejects the
// request. Raises OSError for transport errors (no answer, or no radio).
static mp_obj_t mod_radio_ir_get_supported(void) {
    esp_err_t err = ir_protocol_client_get_supported();
    if (err == ESP_FAIL) {
        return mp_const_false;
    }
    mod_radio_check_err(err);
    return mp_const_true;
}
MP_DEFINE_CONST_FUN_OBJ_0(mod_radio_ir_get_supported_obj, mod_radio_ir_get_supported);

// radio.ir_set_config(frequency_hz, duty_cycle)
static mp_obj_t mod_radio_ir_set_config(mp_obj_t frequency_in, mp_obj_t duty_cycle_in) {
    mp_int_t frequency  = mp_obj_get_int(frequency_in);
    mp_int_t duty_cycle = mp_obj_get_int(duty_cycle_in);
    if (frequency <= 0) {
        mp_raise_ValueError(MP_ERROR_TEXT("frequency_hz must be > 0"));
    }
    if (duty_cycle < 0 || duty_cycle > 100) {
        mp_raise_ValueError(MP_ERROR_TEXT("duty_cycle must be 0..100"));
    }
    ir_protocol_client_config_t config = {
        .frequency_hz = (uint32_t)frequency,
        .duty_cycle   = (uint8_t)duty_cycle,
    };
    mod_radio_check_err(ir_protocol_client_set_config(&config));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_2(mod_radio_ir_set_config_obj, mod_radio_ir_set_config);

// radio.ir_send_nec(address, command)
static mp_obj_t mod_radio_ir_send_nec(mp_obj_t address_in, mp_obj_t command_in) {
    mp_int_t address = mp_obj_get_int(address_in);
    mp_int_t command = mp_obj_get_int(command_in);
    if (address < 0 || address > 0xFFFF || command < 0 || command > 0xFFFF) {
        mp_raise_ValueError(MP_ERROR_TEXT("address and command must be 0..0xFFFF"));
    }
    ir_protocol_client_nec_scan_code_t scan_code = {
        .address = (uint16_t)address,
        .command = (uint16_t)command,
    };
    mod_radio_check_err(ir_protocol_client_send_nec(&scan_code));
    return mp_const_none;
}
MP_DEFINE_CONST_FUN_OBJ_2(mod_radio_ir_send_nec_obj, mod_radio_ir_send_nec);
