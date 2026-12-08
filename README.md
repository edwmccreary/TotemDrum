# TotemDrum

A sample-based drum machine written in C++20. The final hardware runs on a Raspberry Pi 5 with a touch screen,
physical buttons, knobs, sliders, LEDs and pressure-sensitive pads. Development and testing happen on Windows
first, with a desktop test app.

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for how the code is organised and the real-time rules.

## Build targets

| Target           | Platform        | Purpose                                                              |
|------------------|-----------------|----------------------------------------------------------------------|
| `totem_test_app` | Windows, Linux  | Prototype/test app with a simulated front panel (console for now)    |
| `totem_pi_app`   | Linux (Pi 5)    | The hardware app                                                     |
| `totem_tests`    | all             | Unit tests for the engine                                            |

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

## Command-line options (both apps)

```
--list            list audio APIs, output devices and MIDI inputs
--api NAME        audio API (wasapi, asio | alsa, jack)
--device TEXT     output device whose name contains TEXT
--rate HZ         sample rate (default 48000)
--buffer FRAMES   buffer size (default 128)
--periods N       number of buffers, ALSA (default 2)
--midi [TEXT]     open a MIDI input (notes 36-51 play pads 1-16, poly aftertouch = pad pressure)
--kit FOLDER      load WAV files from FOLDER onto pads 1-16 (default: built-in demo kit)
```
