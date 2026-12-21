add_library(totem_engine STATIC
    src/Clock.cpp
    src/CompiledSong.cpp
    src/Effects.cpp
    src/Engine.cpp
    src/SampleBank.cpp
    src/SampleLoader.cpp
    src/Sampler.cpp
    src/Sequencer.cpp
    src/Song.cpp
    src/Room.cpp
    src/Voice.cpp
    src/synth/Jingles.cpp
    src/synth/ModalBody.cpp
    src/synth/ModeTable.cpp
    src/synth/Nodes.cpp
    src/synth/PercussionSynth.cpp
    src/synth/Presets.cpp
    src/synth/SynthPatch.cpp
    src/synth/SynthProgram.cpp)
add_library(totem::engine ALIAS totem_engine)

target_include_directories(totem_engine PUBLIC include)
target_link_libraries(totem_engine PRIVATE dr_wav)
totem_configure_target(totem_engine)
