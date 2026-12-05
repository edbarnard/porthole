cmake_minimum_required(VERSION 3.16)

# Firmware version, reported by the device and checked by OTA tooling.
set(PROJECT_VER "0.3.0")

# Untracked per-machine settings (Wi-Fi credentials, OTA token).
# Copy sdkconfig.defaults.local.example to sdkconfig.defaults.local.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.local")
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.defaults.local")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(clock)
