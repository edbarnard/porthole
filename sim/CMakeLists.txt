# Desktop simulator: runs components/clock_ui in an SDL window (480x480, round mask).
#   cmake -S sim -B sim/build && cmake --build sim/build -j && sim/build/porthole_sim
cmake_minimum_required(VERSION 3.16)
project(porthole_sim C)

set(CMAKE_C_STANDARD 11)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include(FetchContent)

# --- LVGL: same version as the firmware (main/idf_component.yml)
set(LV_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h" CACHE STRING "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "" FORCE)  # enable along with LV_USE_VECTOR_GRAPHIC
FetchContent_Declare(lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG v9.5.0
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(lvgl)

# --- SDL2: use an installed copy if there is one, otherwise build it here
find_package(SDL2 CONFIG QUIET)
if(NOT SDL2_FOUND)
    message(STATUS "SDL2 not found; building it from source")
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL2
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-2.32.10
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(SDL2)
endif()
if(TARGET SDL2::SDL2)
    set(SDL_TARGET SDL2::SDL2)
else()
    set(SDL_TARGET SDL2::SDL2-static)
endif()
target_link_libraries(lvgl PUBLIC ${SDL_TARGET})

# --- The clock UI, shared with the firmware
set(UI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../components/clock_ui")
file(GLOB UI_SRCS CONFIGURE_DEPENDS "${UI_DIR}/src/*.c" "${UI_DIR}/src/faces/*.c")

add_executable(porthole_sim main.c ${UI_SRCS})
target_include_directories(porthole_sim PRIVATE "${UI_DIR}/include" "${UI_DIR}/src")
target_link_libraries(porthole_sim PRIVATE lvgl m)
