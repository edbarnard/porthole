cmake_minimum_required(VERSION 3.16)

# Firmware version, reported by the device and checked by OTA tooling. The GitHub build
# appends the branch and commit (CLOCK_BUILD_TAG, e.g. "0.10.0-main+1a2b3c4"); clocks
# install a build whenever its version differs from the one they run.
set(CLOCK_VERSION "0.12.0")
if(DEFINED ENV{CLOCK_BUILD_TAG} AND NOT "$ENV{CLOCK_BUILD_TAG}" STREQUAL "")
    set(PROJECT_VER "${CLOCK_VERSION}-$ENV{CLOCK_BUILD_TAG}")
else()
    set(PROJECT_VER "${CLOCK_VERSION}")
endif()

# Untracked per-machine settings (Wi-Fi credentials, OTA token).
# Copy sdkconfig.defaults.local.example to sdkconfig.defaults.local.
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.local")
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;sdkconfig.defaults.local")
endif()

# sdkconfig.defaults* only fill in settings that sdkconfig doesn't have yet, so editing a
# value there changes nothing until sdkconfig is regenerated. Warn when they disagree.
# Only names are printed: values can be secrets.
set(_defaults_files "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.local")
    list(APPEND _defaults_files "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults.local")
endif()
# Re-run this check (CMake configure) whenever a defaults file is edited.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_defaults_files})
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig")
    file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig" _current
         REGEX "^(CONFIG_[A-Za-z0-9_]+=|# CONFIG_[A-Za-z0-9_]+ is not set)")
    # What the defaults ask for; a later file overrides an earlier one.
    set(_keys "")
    foreach(_file IN LISTS _defaults_files)
        file(STRINGS "${_file}" _lines REGEX "^CONFIG_[A-Za-z0-9_]+=")
        foreach(_line IN LISTS _lines)
            string(REGEX MATCH "^(CONFIG_[A-Za-z0-9_]+)=(.*)$" _m "${_line}")
            list(APPEND _keys "${CMAKE_MATCH_1}")
            set("_want_${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}")
        endforeach()
    endforeach()
    list(REMOVE_DUPLICATES _keys)
    set(_stale "")
    foreach(_key IN LISTS _keys)
        if("${_want_${_key}}" STREQUAL "n")
            set(_expect "# ${_key} is not set")
        else()
            set(_expect "${_key}=${_want_${_key}}")
        endif()
        set(_have ${_current})
        list(FILTER _have INCLUDE REGEX "^(# )?${_key}(=| is not set)")
        # Settings sdkconfig doesn't have at all (unknown, or hidden by a dependency) are fine.
        if(_have AND NOT _expect IN_LIST _have)
            list(APPEND _stale "${_key}")
        endif()
    endforeach()
    if(_stale)
        list(JOIN _stale "\n    " _stale_text)
        message(WARNING "sdkconfig differs from sdkconfig.defaults* for:\n    ${_stale_text}\n"
                        "Edits to the defaults files only apply when sdkconfig is regenerated:\n"
                        "    rm sdkconfig && idf.py build\n"
                        "(Changes made only in menuconfig will be lost; copy any you want to keep "
                        "into a defaults file first.)")
    endif()
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(porthole)
