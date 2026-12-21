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
  encoders, knobs, sliders, the touch pads and RGB LEDs. `PanelLayout.h` lists what is on the front panel.
  The test app uses `SimControlSurface`, which its GUI drives. The Pi app uses `PiControlSurface`.
* **app_core** (`totem::app_core`): `DrumMachine` owns the engine, the devices and the sample memory, and maps
  control and MIDI input to engine commands. Both apps run the same `DrumMachine`. `Memory` is the internal
  memory: instrument and room presets and songs as JSON files (`Presets.h` reads and writes them, with
  nlohmann/json), loaded into and saved from a `DrumMachine`. At start both apps load the default song.
* **UI:** SDL3 for windows and input, Dear ImGui for drawing. The test app maps the keyboard and mouse wheel onto
  simulated panel controls (`KeyboardMapper`), so the code from the input onwards is the same as on the hardware.
  The test app has two windows: `HardwarePanel` represents the front panel and is played with the mouse, and the
  other holds test controls.
  Next: a shared library that draws the hardware screen. The Pi app will show it full-screen on the touch display,
  and the test app inside the display area of its hardware window.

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
* **Instruments** (`SynthProgram`) are built on the control thread and swapped in by pointer. The old one is freed two
  blocks later, like samples.
* **Events back to the UI** (pad triggered, beat, tempo) go through a bounded queue. If the UI falls behind,
  events are dropped rather than blocking the audio thread.
* **Denormals** are flushed to zero during `process()` on both x86 and ARM64.

## Transport

The engine owns the transport state (`Stopped`, `CountIn`, `Playing`) and the record flag, so the order of
button presses is always handled deterministically on the audio thread.
The app sends only *intents*: `Play`, `TogglePause` and `ToggleRecording`.
The rules are documented at the top of `Engine.h`. The engine also generates the metronome and the count-in
clicks on clock ticks, so they are sample-accurate.

## Instruments and sequencer

* **Instrument rack** (`Instrument.h`): instruments are shared by every sequence and by the live pads.
  Slot 0 holds the `PadRack`, which plays each pad's sample (`Sampler`) or calculated instrument
  (`PercussionSynth`, see [SYNTH.md](SYNTH.md)).
  An instrument has numbered *lanes* (the sampler has one per pad), and each lane takes gate, pitch,
  velocity, pressure, pitch wheel and control inputs.
* **Song model** (`Song.h`, control thread): Song → Sequence (length, loop region, direction, speed, active)
  → Track → Channel → Points `(tick, value)`.
  A track plays one instrument, either one lane of it or all lanes. Each sampler pad has its own track
  with gate, pitch, velocity and pressure channels. An empty pitch channel plays the original pitch.
  A value holds until the next point. Each on-point in a gate channel starts a note.
* **Publishing:** `DrumMachine` edits the `Song`, then `compileSong()` flattens it into a `CompiledSong`,
  which is sent to the engine with `SetSong`. The previous version is freed two audio blocks later, the same
  way as samples. Each compiled song records where its parts were in the previous version.
  This lets the audio thread keep playback position and held notes when the song changes while playing,
  for example while recording.
* **`Sequencer`** (audio thread) maps the song position onto each sequence's own position (speed,
  direction, first pass, then the loop). Rules:
  * Notes held at a loop boundary are released there.
  * Playing backwards, a note starts where it originally ended.
  * Values from several sequences are combined like this:
    * gate: on while any sequence holds it;
    * pitch: never averaged, so different pitches play as separate notes;
    * all other values: the average of the non-zero values from the active sequences.
* **Recording:** while recording, the engine reports live pad playing as `Record*` events at the record
  sequence's position, rounded so that the point is already behind the playhead.
  `TakeRecorder` writes these events into the song as gate, velocity and pressure points.
  `DrumMachine` saves the song at the first note of each take, for 8 levels of undo.

## Touch pads

Each of the 8 touch pads is a vertical Trill Bar touch strip on a pad that senses strikes, pressure and
side-to-side motion. The two parts are independent sensors with separate events:

* **Pad:** `PadStrike`, `PadPressure`, `PadRelease`, `PadSide` (-1..1, sprung back to 0).
* **Strip:** `TouchDown`, `TouchMove`, `TouchUp`, with a position (0 = bottom, 1 = top) and a contact size for up
  to 5 fingers.

`TrillBar` is the sensor's I2C driver and `TrillBarArray` runs all 8. They depend only on the `I2cBus` interface, so
the tests run them on Windows with a pretend sensor. The sensor doesn't say which finger is which, so
`TouchTracker` matches each reading to the one before it. The simulated panel uses the same tracker.

The strip is slower than the pad. At 12 bits a scan takes 5.3 ms plus up to 1 ms of processing, and a read returns
the scan started by the read before it. So strikes must come from the pad's own sensor, and the finger position
arrives several milliseconds *after* the strike. A sound that depends on where the pad was hit has to either start
and then adjust, or wait. Fewer bits scan faster (9 bits: 1.5 ms) but are noisier (`TrillSettings::bits`).

What the controls do (`DrumMachine::touchPad()` holds the live state of each pad):

* **Strike:** plays the pad immediately, never quantized.
* **Finger position:** where the instrument is struck. Other fingers resting on the strip dampen it. Samples ignore both.
* **Note repeat** (F1 turns it on and off): a held pad repeats, and the strip sets the speed instead. The strip has 3 regions: 1/8
  notes at the bottom, 1/16 in the middle, 1/32 at the top (`NoteRepeat.h`). Repeats are quantized to song time,
  generated on the audio thread, and recorded like strikes. With the playhead stopped, the first pad struck sets the
  timing. A repeat less than half an interval after the strike is skipped.
* **Side to side:** sets the release time. Centre is the pad's own release (600 ms), right is longer up to ringing
  out completely, and left is shorter and also dampens the sound while it is held. (That is for samples; for
  instruments its links decide.) The value at the moment of
  letting go counts, so the spring's return doesn't matter. It is recorded as control 72 of the pad's track.
* **Pressure:** recorded. An instrument's links decide what it does; samples ignore it.
* **F3 held:** a finger that lands on a strip sets that pad's pitch, up to 12 semitones up or down.
* **Pad button:** switches the pad between *sequencer* mode (plays its recorded notes plus what is played on it) and
  *free play* (only what is played on it, and nothing is recorded).

F2, F4 and F5 have no function yet.

The default kit is 8 WAV files in `assets/kits/default`, made by `tools/make_default_kit.py`.
A limiter at the end of `Engine::process()` keeps stacked sounds below full scale.

## Timing

* `Clock` produces 96 ticks per quarter note. `Engine::process()` renders in chunks that end exactly on tick
  boundaries and on sequencer events. Because a sequence can run at any speed, its events can fall between
  ticks; they are still sample-accurate.
* External MIDI clock (24 PPQN) sets the tempo from a smoothed estimate of the tick interval.
  Not done yet: phase-lock (PLL) to the incoming ticks.
* Input-to-sound latency = control-loop poll interval (1 ms) + 1-2 audio buffers. At 64 frames and 48 kHz,
  one buffer is 1.33 ms.

## Hardware notes (Pi 5)

* Use a USB or I2S audio interface with a small ALSA period (64 frames) and 2 periods.
  Consider a PREEMPT_RT kernel, and pin the audio thread to an isolated core (`isolcpus`).
* **Trill Bars** (revision C, firmware 3): all 8 fit on one I2C bus. Set the addresses of touch pads 1-8 to
  0x20-0x27 with the solder pads on the back. Reading all 8 takes about 4 ms at 400 kHz but 16 ms at 100 kHz, so set
  `dtparam=i2c_arm=on,i2c_arm_baudrate=400000` in `/boot/firmware/config.txt`.
  Don't touch the strips while the app starts: that is when they measure their "no touch" level.
* The display, pad sensors and microcontroller are described in [HARDWARE.md](HARDWARE.md).
