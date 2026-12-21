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

# --- nlohmann/json: reading and writing preset and song files ------------------------------------
set(JSON_Install OFF CACHE BOOL "" FORCE)
FetchContent_Declare(json
    URL      https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d)
FetchContent_MakeAvailable(json)

# --- SDL3 + Dear ImGui: windows, input and GUI (desktop test app; later the Pi screen too) -------
if(TOTEM_BUILD_TEST_APP)
    set(SDL_SHARED  OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC  ON  CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS   OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG        release-3.4.22
        GIT_SHALLOW    TRUE)

    FetchContent_Declare(imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG        v1.93.1
        GIT_SHALLOW    TRUE)

    FetchContent_MakeAvailable(SDL3 imgui)

    # Dear ImGui has no CMake build of its own.
    add_library(imgui STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_demo.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp)
    target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
    target_link_libraries(imgui PUBLIC SDL3::SDL3)
endif()

# --- doctest: unit tests -------------------------------------------------------------------------
if(TOTEM_BUILD_TESTS)
    set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
    FetchContent_Declare(doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG        v2.4.11
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(doctest)
endif()
