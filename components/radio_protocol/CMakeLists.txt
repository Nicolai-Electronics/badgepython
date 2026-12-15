# Clients for the services of the radio co-processor (the ESP32-C6 on
# ESP32-P4 boards), reached through esp-hosted's custom data channel:
#  - radio_system_protocol_client: firmware information, configuration and
#    the radio's NVS.
#  - radio_ir_protocol_client: the infrared transmitter.
# Used by main/main.c (initialisation) and by the python component (the
# radio module's bindings). On other targets every function returns
# ESP_ERR_NOT_SUPPORTED.

idf_build_get_property(idf_target IDF_TARGET)
set(radio_protocol_requires freertos log)
if("${idf_target}" STREQUAL "esp32p4")
    list(APPEND radio_protocol_requires esp-hosted-tanmatsu)
endif()

idf_component_register(
    SRCS
        "radio_ir_protocol_client.c"
        "radio_system_protocol_client.c"
    INCLUDE_DIRS
        "."
    REQUIRES
        ${radio_protocol_requires}
)
