# Application logic shared by the test app and the Pi app: wires the engine to audio/MIDI
# devices and to whichever ControlSurface the app provides.
add_library(totem_app_core STATIC
    src/AppOptions.cpp
    src/DrumMachine.cpp
    src/InstrumentVisual.cpp
    src/PadParameters.cpp
    src/RoomVisual.cpp
    src/TakeRecorder.cpp)
add_library(totem::app_core ALIAS totem_app_core)

target_include_directories(totem_app_core PUBLIC include)
target_link_libraries(totem_app_core PUBLIC totem::engine totem::platform totem::hal)
target_compile_definitions(totem_app_core PRIVATE
    TOTEM_DEFAULT_KIT_DIR="${PROJECT_SOURCE_DIR}/assets/kits/default")
totem_configure_target(totem_app_core)
