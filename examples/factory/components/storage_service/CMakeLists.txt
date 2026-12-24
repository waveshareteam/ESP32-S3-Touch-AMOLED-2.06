idf_component_register(
    SRCS "storage_service.c"
    INCLUDE_DIRS "include"
    REQUIRES media_io fatfs esp_hw_support esp_timer
)
