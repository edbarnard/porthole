# Built by ESP-IDF as a component, and directly by sim/CMakeLists.txt for the desktop simulator.
# CONFIGURE_DEPENDS re-runs the glob on every build so new face files are picked up
# automatically; ESP-IDF also evaluates this file in script mode, where it isn't allowed.
if(CMAKE_SCRIPT_MODE_FILE)
    set(glob_opts "")
else()
    set(glob_opts CONFIGURE_DEPENDS)
endif()
file(GLOB CLOCK_UI_SRCS ${glob_opts} "${CMAKE_CURRENT_LIST_DIR}/src/*.c" "${CMAKE_CURRENT_LIST_DIR}/src/faces/*.c")

idf_component_register(
    SRCS ${CLOCK_UI_SRCS}
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES lvgl__lvgl
)
