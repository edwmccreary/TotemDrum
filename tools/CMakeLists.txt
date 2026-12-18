add_executable(totem_synth_lab synth_lab/main.cpp)
target_link_libraries(totem_synth_lab PRIVATE totem::engine)
totem_configure_target(totem_synth_lab)
