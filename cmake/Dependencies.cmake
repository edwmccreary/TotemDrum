# Third-party dependencies, fetched at configure time and pinned to release tags.
include(FetchContent)

# Some dependencies declare cmake_minimum_required() older than CMake 4 accepts.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

find_package(Threads REQUIRED)

# --- RtAudio: audio device I/O (WASAPI + ASIO on Windows, ALSA [+ JACK] on Linux) ---------------
set(RTAUDIO_BUILD_STATIC_LIBS     ON  CACHE BOOL "" FORCE)
set(RTAUDIO_BUILD_TESTING         OFF CACHE BOOL "" FORCE)
set(RTAUDIO_TARGETNAME_UNINSTALL  "rtaudio-uninstall" CACHE STRING "" FORCE)
if(WIN32)
    set(RTAUDIO_API_WASAPI ON  CACHE BOOL "" FORCE)
    set(RTAUDIO_API_ASIO   ON  CACHE BOOL "" FORCE)
    set(RTAUDIO_API_DS     OFF CACHE BOOL "" FORCE)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(RTAUDIO_API_ALSA   ON                 CACHE BOOL "" FORCE)
    set(RTAUDIO_API_PULSE  OFF                CACHE BOOL "" FORCE)
    set(RTAUDIO_API_JACK   ${TOTEM_WITH_JACK} CACHE BOOL "" FORCE)
endif()

FetchContent_Declare(rtaudio
    GIT_REPOSITORY https://github.com/thestk/rtaudio.git
    GIT_TAG        6.0.1
    GIT_SHALLOW    TRUE)

# --- RtMidi: MIDI I/O (WinMM on Windows, ALSA [+ JACK] on Linux) ---------------------------------
set(RTMIDI_BUILD_STATIC_LIBS    ON  CACHE BOOL "" FORCE)
set(RTMIDI_BUILD_TESTING        OFF CACHE BOOL "" FORCE)
set(RTMIDI_TARGETNAME_UNINSTALL "rtmidi-uninstall" CACHE STRING "" FORCE)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(RTMIDI_API_ALSA ON                 CACHE BOOL "" FORCE)
    set(RTMIDI_API_JACK ${TOTEM_WITH_JACK} CACHE BOOL "" FORCE)
endif()

FetchContent_Declare(rtmidi
    GIT_REPOSITORY https://github.com/thestk/rtmidi.git
    GIT_TAG        6.0.0
    GIT_SHALLOW    TRUE)

FetchContent_MakeAvailable(rtaudio rtmidi)

# --- doctest: unit tests -------------------------------------------------------------------------
if(TOTEM_BUILD_TESTS)
    set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
    FetchContent_Declare(doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG        v2.4.11
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(doctest)
endif()
