add_library(totem_engine STATIC
    src/Clock.cpp
    src/Engine.cpp
    src/SampleBank.cpp
    src/SampleLoader.cpp
    src/Voice.cpp)
add_library(totem::engine ALIAS totem_engine)

target_include_directories(totem_engine PUBLIC include)
target_link_libraries(totem_engine PRIVATE dr_wav)
totem_configure_target(totem_engine)
