/*
 * Internal header shared by the source files that make up the "radio"
 * MicroPython module: modradio.c (WiFi, plus the module table itself) and
 * modradio_protocol.c (the radio co-processor's system and IR services).
 */

#pragma once

#include "py/obj.h"

// modradio_protocol.c: radio_system_protocol_client.h
MP_DECLARE_CONST_FUN_OBJ_0(mod_radio_system_get_information_obj);
MP_DECLARE_CONST_FUN_OBJ_2(mod_radio_system_set_configuration_obj);
MP_DECLARE_CONST_FUN_OBJ_VAR_BETWEEN(mod_radio_system_nvs_list_obj);
MP_DECLARE_CONST_FUN_OBJ_3(mod_radio_system_nvs_read_obj);
MP_DECLARE_CONST_FUN_OBJ_VAR_BETWEEN(mod_radio_system_nvs_write_obj);
MP_DECLARE_CONST_FUN_OBJ_3(mod_radio_system_nvs_delete_obj);

// modradio_protocol.c: radio_ir_protocol_client.h
MP_DECLARE_CONST_FUN_OBJ_0(mod_radio_ir_get_supported_obj);
MP_DECLARE_CONST_FUN_OBJ_2(mod_radio_ir_set_config_obj);
MP_DECLARE_CONST_FUN_OBJ_2(mod_radio_ir_send_nec_obj);
