# Hardware abstraction layer: the physical controls (buttons, encoders, knobs, sliders,
# pressure pads) and LEDs. Apps pick an implementation:
#   totem::hal_sim - simulated surface driven by the desktop test app's GUI
#   totem::hal_pi  - the real hardware on the Raspberry Pi

add_library(totem_hal INTERFACE)
add_library(totem::hal ALIAS totem_hal)
target_include_directories(totem_hal INTERFACE include)

add_library(totem_hal_sim STATIC src/SimControlSurface.cpp)
add_library(totem::hal_sim ALIAS totem_hal_sim)
target_link_libraries(totem_hal_sim PUBLIC totem::hal)
totem_configure_target(totem_hal_sim)

if(TOTEM_BUILD_PI_APP)
    add_library(totem_hal_pi STATIC src/PiControlSurface.cpp)
    add_library(totem::hal_pi ALIAS totem_hal_pi)
    target_link_libraries(totem_hal_pi PUBLIC totem::hal)
    totem_configure_target(totem_hal_pi)
endif()
