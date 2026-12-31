cmake_minimum_required(VERSION 3.6)

project(CreatiVemu2Android)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The real CreatiVemu2 sources live in src/ at the repository root, four
# directories above this file (src -> jni -> app -> android -> repo root).
# They are referenced directly (not copied) so Windows/Linux/Android/Web all
# build from a single source of truth.
get_filename_component(CREATIVEMU_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)

set(CREATIVEMU_SOURCES
    ${CREATIVEMU_ROOT}/src/main.cpp
    ${CREATIVEMU_ROOT}/src/audio/sn76496.cpp
    ${CREATIVEMU_ROOT}/src/cpu/cpu6502.cpp
    ${CREATIVEMU_ROOT}/src/font/font.cpp
    ${CREATIVEMU_ROOT}/src/joystick/joystick.cpp
    ${CREATIVEMU_ROOT}/src/keyboard/keyboard.cpp
    ${CREATIVEMU_ROOT}/src/mem/cvmemory.cpp
    ${CREATIVEMU_ROOT}/src/menu/menu.cpp
    ${CREATIVEMU_ROOT}/src/pia/6821pia.cpp
    ${CREATIVEMU_ROOT}/src/savestate/savestate.cpp
    ${CREATIVEMU_ROOT}/src/touch/touch_controls.cpp
    ${CREATIVEMU_ROOT}/src/video/drv9918.cpp
    ${CREATIVEMU_ROOT}/src/video/tms9918.cpp
)

# SDLActivity/SDL_android_main.c expects a shared library named "main" that
# exports SDL_main() (see SDL_main.h: main() is renamed to SDL_main() when
# SDL_MAIN_HANDLED is NOT defined, which is the case here).
add_library(main SHARED ${CREATIVEMU_SOURCES})

if(DEFINED CVEMU_ANDROID_TV AND CVEMU_ANDROID_TV)
    target_compile_definitions(main PRIVATE CVEMU_ANDROID_TV=1)
endif()

target_include_directories(main PRIVATE ${CREATIVEMU_ROOT}/src)

find_library(ZLIB_LIB z)
find_library(LOG_LIB log)

target_link_libraries(main SDL2 ${ZLIB_LIB} ${LOG_LIB})
