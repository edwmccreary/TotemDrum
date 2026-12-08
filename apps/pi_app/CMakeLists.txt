# The app that runs on the Raspberry Pi 5 hardware.
add_executable(totem_pi_app main.cpp)
target_link_libraries(totem_pi_app PRIVATE totem::app_core totem::hal_pi)
totem_configure_target(totem_pi_app)
