# TotemDrum

A drum machine written in C++20, with samples and calculated percussion instruments. The final hardware runs on a Raspberry Pi 5 with a touch screen,
8 touch pads and physical buttons. Development and testing happen on Windows
first, with a desktop test app.

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for how the code is organised and the real-time rules,
[docs/SYNTH.md](docs/SYNTH.md) for the percussion synthesizer, and [docs/HARDWARE.md](docs/HARDWARE.md) for the parts.

## Build targets

| Target           | Platform        | Purpose                                                              |
|------------------|-----------------|----------------------------------------------------------------------|
| `totem_test_app` | Windows, Linux  | Prototype/test app: SDL3 + Dear ImGui window, simulated front panel  |
| `totem_pi_app`   | Linux (Pi 5)    | The hardware app                                                     |
| `totem_tests`    | all             | Unit tests                                                           |
| `totem_synth_lab`| all             | Speed test of the synthesizer; can write demo WAV files              |

## Building on Windows

Needs Visual Studio 2026 (C++ workload), CMake 3.24+ and Git. Dependencies are fetched automatically.

```powershell
cmake --preset windows
cmake --build --preset windows-debug        # or windows-release
ctest --preset windows-debug
.\build\windows\bin\Debug\totem_test_app.exe --list
.\build\windows\bin\Debug\totem_test_app.exe --api asio --buffer 64
```

For low latency on Windows use an ASIO driver (your audio interface's own, or ASIO4ALL).
WASAPI works too but runs in shared mode, which adds latency.

## Building on the Raspberry Pi 5

On 64-bit Raspberry Pi OS (Bookworm or later), build natively on the Pi:

```bash
sudo apt install build-essential cmake git libasound2-dev
cmake --preset pi-release
cmake --build --preset pi-release
./build/pi-release/bin/totem_pi_app --list
./build/pi-release/bin/totem_pi_app --device "your interface" --buffer 64 --periods 2
```

To let the audio thread use real-time scheduling, give your user rtprio permission
(for example add `@audio - rtprio 95` and `@audio - memlock unlimited` to `/etc/security/limits.d/audio.conf`
and add the user to the `audio` group).

## Test app controls

The **Hardware** window represents the front panel and is played with the mouse:

| Mouse                        | Hardware                                                     |
|------------------------------|--------------------------------------------------------------|
| Click a touch pad            | Strike, with a finger at that height on the touch strip. The velocity slider is in the Test App window |
| Hold                         | Pressure rises to full in about a second                     |
| Drag up/down                 | Slide the finger. With note repeat on: 1/8 (bottom), 1/16 (middle), 1/32 (top) |
| Right-click a touch pad      | Leave a resting finger there, or take it away                |
| Drag left/right              | Left dampens the sound, right lets it ring out               |
| Click a pad button (1-8)     | Switch the pad above between sequencer mode and free play    |
| F1                           | Note repeat on/off                                           |
| F3, held + touch strip       | Set that pad's pitch (right-click F3 to keep it held)        |
| F2, F4, F5                   | Nothing yet                                                  |

The **Test App** window has two tabs. *Sounds* chooses a sample, hand drum or marimba for each pad, with sliders for
the instrument's settings and links. *Status* shows what the drum machine receives.
Use the Release build for playing: Debug is several times slower.

The keyboard and mouse wheel simulate the hardware buttons and jog wheel
(mapping table in `apps/test_app/KeyboardMapper.cpp`):

| Input        | Hardware control | Action                                                                  |
|--------------|------------------|-------------------------------------------------------------------------|
| Space        | Play             | Start the playhead from the beginning (count-in first if recording is armed) |
| Left Alt     | Pause            | Pause / resume from the same position; hold 1 s to stop all sounds      |
| Right Ctrl   | Record           | Recording on/off: immediate while playing, armed while stopped          |
| Right Alt    | Undo             | Undo everything recorded since the playhead last started/resumed (8 levels) |
| F1 - F5      | Function buttons | See above                                                               |
| Mouse wheel  | Jog wheel        | Change the current value by 1 per notch, Shift = 10 (tempo for now)     |

Stopping or pausing turns recording off. Sounds that are already playing keep ringing when the playhead stops.
The count-in is one bar. The metronome always clicks while recording, and during normal playback only if you
enable it.

## Command-line options (both apps)

```
--list            list audio APIs, output devices and MIDI inputs
--api NAME        audio API (wasapi, asio | alsa, jack)
--device TEXT     output device whose name contains TEXT
--rate HZ         sample rate (default 48000)
--buffer FRAMES   buffer size (default 128)
--periods N       number of buffers, ALSA (default 2)
--midi [TEXT]     open a MIDI input (notes 36-43 play pads 1-8, poly aftertouch = pad pressure)
--kit FOLDER      load WAV files from FOLDER onto pads 1-8 (default: assets/kits/default)
```
