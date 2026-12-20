add_library(totem_platform STATIC
    src/AudioDevice.cpp
    src/MidiInput.cpp)
add_library(totem::platform ALIAS totem_platform)

target_include_directories(totem_platform PUBLIC include)
target_link_libraries(totem_platform
    PRIVATE rtaudio rtmidi
    PUBLIC Threads::Threads)
if(WIN32)
    target_link_libraries(totem_platform PRIVATE ole32) # listing the outputs Windows has (AudioDevice)
endif()
totem_configure_target(totem_platform)
