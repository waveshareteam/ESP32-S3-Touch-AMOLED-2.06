set(PROJ_SRC ${CMAKE_CURRENT_LIST_DIR})

idf_component_register(
    SRCS "Rtc.cpp"
    INCLUDE_DIRS ${PROJ_SRC}
    REQUIRES brookesia_core amoled_display pcf85063a
    WHOLE_ARCHIVE
)

set_source_files_properties(
    "Rtc.cpp"
    PROPERTIES COMPILE_FLAGS "-Wno-missing-field-initializers"
)
