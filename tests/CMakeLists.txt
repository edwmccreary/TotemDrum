add_executable(totem_tests
    test_main.cpp
    test_clock.cpp
    test_effects.cpp
    test_engine.cpp
    test_instrument_view.cpp
    test_memory.cpp
    test_pad_playing.cpp
    test_recording.cpp
    test_room.cpp
    test_sample_bank.cpp
    test_scrape.cpp
    test_sequencer.cpp
    test_spsc_queue.cpp
    test_stick_bounce.cpp
    test_synth.cpp
    test_touch_pads.cpp
    test_transport.cpp
    test_undo_and_hold.cpp)
target_link_libraries(totem_tests PRIVATE totem::engine totem::app_core totem::hal_sim doctest::doctest)
target_compile_definitions(totem_tests PRIVATE DOCTEST_CONFIG_USE_STD_HEADERS)
totem_configure_target(totem_tests)

add_test(NAME totem_tests COMMAND totem_tests)
