# Desktop prototype/test app (Windows and Linux). For now a console harness; the GUI
# (test controls window + a window that mirrors the hardware screen) comes next.
add_executable(totem_test_app main.cpp)
target_link_libraries(totem_test_app PRIVATE totem::app_core totem::hal_sim)
if(WIN32)
    target_link_libraries(totem_test_app PRIVATE winmm) # timeBeginPeriod
endif()
totem_configure_target(totem_test_app)
