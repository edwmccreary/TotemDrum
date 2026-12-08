# Application logic shared by the test app and the Pi app: wires the engine to audio/MIDI
# devices and to whichever ControlSurface the app provides.
add_library(totem_app_core STATIC
    src/AppOptions.cpp
    src/DemoKit.cpp
    src/DrumMachine.cpp)
add_library(totem::app_core ALIAS totem_app_core)

target_include_directories(totem_app_core PUBLIC include)
target_link_libraries(totem_app_core PUBLIC totem::engine totem::platform totem::hal)
totem_configure_target(totem_app_core)
