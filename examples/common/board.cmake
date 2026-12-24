# Apply the selected board first. The original project flash and PSRAM
# settings must take precedence over the board pack's 32 MB defaults.
set(board_defaults "${CMAKE_SOURCE_DIR}/components/gen_bmgr_codes/board_manager.defaults")
if(EXISTS "${board_defaults}")
    set(SDKCONFIG_DEFAULTS "${board_defaults};sdkconfig.defaults")
endif()
