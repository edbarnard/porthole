# Built by ESP-IDF as a component, and directly by sim/CMakeLists.txt for the desktop simulator.
file(GLOB CLOCK_UI_SRCS "${CMAKE_CURRENT_LIST_DIR}/src/*.c" "${CMAKE_CURRENT_LIST_DIR}/src/faces/*.c")

idf_component_register(
    SRCS ${CLOCK_UI_SRCS}
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src"
    REQUIRES lvgl__lvgl
)
