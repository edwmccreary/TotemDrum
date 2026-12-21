# Desktop prototype/test app (Windows and Linux): the full drum machine with a simulated front
# panel. One window represents the hardware (HardwarePanel), the other holds test controls.
add_executable(totem_test_app
    main.cpp
    FileButtons.cpp
    HardwarePanel.cpp
    InstrumentPanel.cpp
    KeyboardMapper.cpp)
target_link_libraries(totem_test_app PRIVATE totem::app_core totem::hal_sim imgui SDL3::SDL3)
if(WIN32)
    target_link_libraries(totem_test_app PRIVATE winmm) # timeBeginPeriod
endif()
totem_configure_target(totem_test_app)
