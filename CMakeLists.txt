cmake_minimum_required(VERSION 3.24)

project(TotemDrum
    VERSION 0.1.0
    DESCRIPTION "Sample-based drum machine (Windows test app + Raspberry Pi 5 hardware app)"
    LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Put every executable in one place (build/<preset>/bin[/<config>]).
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(_totem_is_linux ON)
else()
    set(_totem_is_linux OFF)
endif()

option(TOTEM_BUILD_TEST_APP     "Build the desktop prototype/test app"                 ON)
option(TOTEM_BUILD_PI_APP       "Build the Raspberry Pi hardware app"                  ${_totem_is_linux})
option(TOTEM_BUILD_TESTS        "Build unit tests"                                     ON)
option(TOTEM_PI_TUNING          "Tune code generation for the Pi 5 (Cortex-A76)"       OFF)
option(TOTEM_WITH_JACK          "Enable JACK audio/MIDI backends on Linux"             OFF)
option(TOTEM_WARNINGS_AS_ERRORS "Treat compiler warnings as errors"                    OFF)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
include(CompilerOptions)
include(Dependencies)

add_subdirectory(third_party)
add_subdirectory(engine)     # real-time audio engine: no OS or device dependencies
add_subdirectory(platform)   # audio + MIDI device I/O (RtAudio / RtMidi)
add_subdirectory(hal)        # hardware abstraction: buttons, knobs, sliders, pads, LEDs
add_subdirectory(app_core)   # shared application logic used by every app
add_subdirectory(apps)       # test_app (desktop) and pi_app (hardware)
add_subdirectory(tools)      # synth speed test and WAV demos

if(TOTEM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
