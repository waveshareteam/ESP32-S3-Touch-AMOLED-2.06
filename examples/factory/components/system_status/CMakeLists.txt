idf_component_register(
    SRCS "system_status.cpp"
    INCLUDE_DIRS "include"
    REQUIRES
        brookesia_core
        amoled_display
        esp_driver_i2c
        esp_event
        esp_netif
        esp_wifi
        nvs_flash
        cube32esp__xpowerslib
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
