cmake_minimum_required(VERSION 3.16)

project(CreatiVemu2Web LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(CREATIVEMU_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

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

add_executable(cvemu2 ${CREATIVEMU_SOURCES})

target_include_directories(cvemu2 PRIVATE ${CREATIVEMU_ROOT}/src)

target_compile_options(cvemu2 PRIVATE
    -O2
    -sUSE_SDL=2
    -sUSE_ZLIB=1
)

target_link_options(cvemu2 PRIVATE
    -O2
    -sUSE_SDL=2
    -sUSE_ZLIB=1
    -sALLOW_MEMORY_GROWTH=1
    -sINITIAL_MEMORY=33554432
    "SHELL:-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','FS']"
    "SHELL:-sEXPORTED_FUNCTIONS=['_main','_cv_web_load_rom','_cv_web_reset','_cv_web_set_paused','_cv_web_is_paused','_cv_web_set_audio','_cv_web_set_volume','_cv_web_save_state','_cv_web_load_state','_cv_web_key']"
    "SHELL:--preload-file ${CREATIVEMU_ROOT}/bin/bios@/bios"
)

set_target_properties(cvemu2 PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/dist"
    OUTPUT_NAME "cvemu2"
    SUFFIX ".js"
)
