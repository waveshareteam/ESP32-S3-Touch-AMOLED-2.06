idf_component_register(SRCS "media_io.c" INCLUDE_DIRS "include"
    REQUIRES amoled_display esp_driver_i2s esp_driver_gpio esp_driver_sdmmc fatfs spiffs sdmmc)
