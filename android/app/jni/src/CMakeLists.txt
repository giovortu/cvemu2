cmake_minimum_required(VERSION 3.6)

project(CreatiVemu2Android)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The real CreatiVemu2 sources live at the repository root, four directories
# above this file (src -> jni -> app -> android -> repo root). They are
# referenced directly (not copied) so Windows/Linux/Android all build from
# a single source of truth.
get_filename_component(CREATIVEMU_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)

set(CREATIVEMU_SOURCES
    ${CREATIVEMU_ROOT}/main.cpp
    ${CREATIVEMU_ROOT}/audio/sn76496.cpp
    ${CREATIVEMU_ROOT}/cpu/cpu6502.cpp
    ${CREATIVEMU_ROOT}/font/font.cpp
    ${CREATIVEMU_ROOT}/joystick/joystick.cpp
    ${CREATIVEMU_ROOT}/keyboard/keyboard.cpp
    ${CREATIVEMU_ROOT}/mem/cvmemory.cpp
    ${CREATIVEMU_ROOT}/menu/menu.cpp
    ${CREATIVEMU_ROOT}/pia/6821pia.cpp
    ${CREATIVEMU_ROOT}/savestate/savestate.cpp
    ${CREATIVEMU_ROOT}/touch/touch_controls.cpp
    ${CREATIVEMU_ROOT}/video/drv9918.cpp
    ${CREATIVEMU_ROOT}/video/tms9918.cpp
)

# SDLActivity/SDL_android_main.c expects a shared library named "main" that
# exports SDL_main() (see SDL_main.h: main() is renamed to SDL_main() when
# SDL_MAIN_HANDLED is NOT defined, which is the case here).
add_library(main SHARED ${CREATIVEMU_SOURCES})

target_include_directories(main PRIVATE ${CREATIVEMU_ROOT})

find_library(ZLIB_LIB z)
find_library(LOG_LIB log)

target_link_libraries(main SDL2 ${ZLIB_LIB} ${LOG_LIB})
