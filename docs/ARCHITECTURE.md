# Architecture

## Layers

```
apps/test_app  apps/pi_app         <- thin executables: pick a ControlSurface + UI, run the loop
        \         /
       app_core (DrumMachine)      <- shared app logic: routing, MIDI mapping, LEDs, sample lifetime
      /      |        \
  engine   platform    hal         <- engine: pure DSP / sequencing, no OS or device code
                                      platform: audio + MIDI devices (RtAudio, RtMidi)
                                      hal: front-panel controls + LEDs (simulated or Pi hardware)
```

* **engine** (`totem::engine`): the drum machine's sound and timing. It has no dependency on devices,
  threads or GUIs, so it builds and tests identically on Windows and the Pi, and can render offline.
* **platform** (`totem::platform`): opens the audio output and MIDI input. On Windows that is WASAPI or ASIO
  and WinMM. On Linux it is ALSA, with JACK optional (`-DTOTEM_WITH_JACK=ON`).
* **hal** (`totem::hal`, `totem::hal_sim`, `totem::hal_pi`): the `ControlSurface` interface covers buttons,
  encoders, knobs, sliders, pad strike/pressure/release and RGB LEDs.
  The test app uses `SimControlSurface`, which its GUI drives. The Pi app uses `PiControlSurface`.
* **app_core** (`totem::app_core`): `DrumMachine` owns the engine, the devices and the sample memory, and maps
  control and MIDI input to engine commands. Both apps run the same `DrumMachine`.
* **UI (next step):** a shared library that draws the hardware screen. The Pi app shows it full-screen on the
  touch display. The test app shows it in its own window, next to a separate window of test controls.

## Threads

| Thread         | Runs                                  | Talks to the engine through                  |
|----------------|---------------------------------------|----------------------------------------------|
| Audio          | `Engine::process()` (device callback) | -                                            |
| Control / UI   | `DrumMachine::update()` and the UI    | `CommandSource::Control` queue, event queue  |
| MIDI driver    | `DrumMachine::handleMidi()`           | `CommandSource::Midi` queue                  |

Each queue is a wait-free single-producer/single-consumer ring (`SpscQueue`), and each producer thread has its
own queue. `DrumMachine` is not thread-safe: only the control thread may call it.

## Real-time rules for the audio thread

Code reachable from `Engine::process()` must never:

* allocate or free memory (no `new`, `std::vector` growth, `std::string`, `std::function` copies, `shared_ptr` release)
* lock a mutex, wait, sleep, or make system calls (file I/O, logging, printing)
* throw exceptions

How the design meets these rules:

* **Samples** are loaded on the control thread. `SampleBank` keeps each sample alive with a `shared_ptr`, and
  the engine gets only a raw pointer. When a pad stops using a sample, the bank frees it after the engine
  has completed two more blocks. By then no audio-thread code can still be reading it.
* **Events back to the UI** (pad triggered, beat, tempo) go through a bounded queue. If the UI falls behind,
  events are dropped rather than blocking the audio thread.
* **Denormals** are flushed to zero during `process()` on both x86 and ARM64.

## Timing

* `Clock` produces 96 ticks per quarter note. `Engine::process()` renders in chunks that end exactly on tick
  boundaries, so anything tick-driven (the sequencer, MIDI clock out) is sample-accurate.
* External MIDI clock (24 PPQN) sets the tempo from a smoothed estimate of the tick interval.
  Not done yet: phase-lock (PLL) to the incoming ticks.
* Input-to-sound latency = control-loop poll interval (1 ms) + 1-2 audio buffers. At 64 frames and 48 kHz,
  one buffer is 1.33 ms.

## Hardware notes (Pi 5)

* Use a USB or I2S audio interface with a small ALSA period (64 frames) and 2 periods.
  Consider a PREEMPT_RT kernel, and pin the audio thread to an isolated core (`isolcpus`).
* Pressure-sensitive pads need fast, steady scanning (around 1 kHz or more per pad). A small co-processor
  MCU (for example an RP2040) can scan the pad sensors and knobs and send events to the Pi over USB or UART.
  That is usually more reliable than reading ADCs from Linux userspace.
