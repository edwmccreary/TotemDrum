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
| Drag left/right              | Left dampens the sound, right lets it ring out (a tambourine: shakes it) |
| Shift + drag left/right      | Move a touch pad side to side without striking it: shakes a tambourine |
| Click a pad button (1-8)     | Switch the pad above between sequencer mode and free play (lit = free play). In pad control and edit mode: choose a pad or page |
| F1 (or Numpad 1)             | Note repeat on/off                                           |
| F2 (or Numpad 2)             | Pad control mode on/off                                      |
| F3 (or Numpad 3), held + strip | Set that pad's pitch (right-click F3 to keep it held)      |
| F4 (or Numpad 4)             | Edit mode on/off                                             |
| F5 (or Numpad 5)             | Sequence mode on/off (to be designed)                        |

**Function modes.** F2, F4 and F5 turn each other off. The touch display shows the mode.

* **Main (no mode on):** the display is split in two: the instrument on the left, the room on the right.

  *The room* (right) is a wireframe box seen from a fixed corner, above and behind the listener, always as large as
  fits. Each pad that stands in the room is a numbered dot with a line down to its shadow on the floor, rippling as
  it sounds; the listener is a head with its nose the way it faces; the origin point is a small cross with its axes.
  The walls are cool and bright when hard (Tone), warm when soft, more solid the livelier they are (Bounce). For the
  pad on the left, lines show how its sound reaches the listener, straight and off each of the six walls, and each
  strike sends a pulse along them in slow motion so the echoes arrive one after another; through a wall, a dashed
  line. Underneath: the room's size and how long its echo lasts, and the pads heard dry.
  Full description: `app_core/include/totem/app/RoomVisual.h`.

  *The instrument* (left) is a live picture of the pad struck last, seen from above. The drum head or
  marimba bar is coloured by how each point moves, in slow motion: warm colours (red to yellow) moving up, cool ones
  (violet to cyan) moving down, brighter the faster, black where it is still. The ring around the outside drains as
  the sound dies away. Each strike shows the striker where it lands: its shape and colour show the hardness (round and
  orange = soft, pointed and blue-white = hard), its size the weight, its footprint the width, its trail the speed;
  it bounces off when its damping is low and sinks in, blurred, when it is high, and tilts towards the rim with Edge.
  Resting fingers are soft lavender shapes, pressure a magenta glow, side motion shifts the whole drum. The shell or
  resonator glows with its own sound, snare wires shimmer, noise throws sparks, and Filter, Drive and Output are cards. A hi-hat shows its bottom cymbal peeking out as far as the cymbals are apart, a lavender rim when they
  are pressed together and sparks when they clash; on the right it is drawn from the side, opening and closing, with
  its pedal, the foot resting on it (lifted by the finger, dropping back when let go), and a gauge of the pedal part
  of the strip. A kick is also drawn from the side: the pedal swinging the
  beater in (held against the head while it is buried), both heads bending, the air inside glowing, the port and the
  pillow on the rock kick. A tambourine shows its skin (or the open ring and its handle), the frame, and the jingles
  glowing as they ring, with rays at each clash and lavender while pressing chokes them; on the right it is drawn from
  the side: the arm moving it, the frame following a little behind, the jingles sliding in their slots, the other hand
  hitting it, the frame's acceleration and a gauge of the pad's side motion. A sample pad shows its touch strip as a box: fingers, pressure
  as colour, side motion as movement. The instrument from the side stands in a column on the right of the left half,
  and the cards in a row underneath.
  Full description: `app_core/include/totem/app/InstrumentVisual.h`.

* **Pad control (F2):** press a pad button to choose a pad. All 8 touch pads then play that pad, each with its own
  value of one setting. By default it's the pitch: pads 1-8 go up the scale from the root note (both chosen in the
  Test App window). Other settings go from lowest (pad 1) to highest (pad 8). Recorded notes keep their value. The
  pad's own settings don't change, so it sounds as before once F2 is off.
* **Edit (F4):** press a pad button to choose the pad to edit; press another to edit that one. The left half shows
  that pad's instrument (whatever else is played), the right half its settings. Along the top of the right half is a
  bar of tabs, one for each page, named after what is on it ("Pad", "Room", "Cymbal", ...): touch a tab to open its
  page. When there are more tabs than fit, touch the arrows at the ends of the bar to scroll it. A page holds up to 8
  settings in a 2 x 4 grid, one per touch pad (pads 1-4 on top). Where your finger touches a strip sets the value:
  the bottom end is the lowest, the top end the highest. Page 1 is the pad's own settings (pitch, level, pan,
  outputs), page 2 where it stands in the room (in the room or dry, X, Y, Z), then the instrument's parts, as many
  pages as they take. In the test app, click the tabs on the screen.

**Free play and recording.** Hitting a pad that is in free play while recording clears what was recorded on it and
records it afresh; the pad switches back to sequencer mode.

The **Test App** window has three tabs. *Main* holds the settings for the whole machine: the main volume (the panel's
volume knob, sent as the knob would be; its travel follows an audio taper, half way is -18 dB), the song (Load, Save,
Save As), the room (Load room, Save room as; width, depth and
height; Bounce, from dead to very live walls; Tone, from soft dark walls to hard bright ones), the listener (X, Y, Z
from the origin point, and which way it faces), the origin point (X, Y, Z from the middle of the floor), whether
points may stand outside the walls, how the room is heard (automatic, headphones or speakers) and the metronome.
*Sounds* sets the scale and root note for pad control, and chooses a sample or an
instrument (hand drum, marimba, tabla dayan and bayan, rock and jazz kicks, snare, hi-hat, four tambourines) for each pad, with sliders for its settings and
links, and where the pad stands in the room (or dry). Its *Load* and *Save As* buttons load an instrument preset onto
the pad, or save what the pad plays as one.

**Effects.** Each pad can have up to four effects, run in order: a *delay* (its time in milliseconds, or synced to
the tempo as a note length from 1/32 to a whole note, dotted and triplet too; feedback, tone, ping-pong and mix) and a
*reverb* (size, decay, tone, pre-delay, width and mix). Each is either *before the room*, on the pad's own sound,
which then goes into the room and is heard from where the pad stands, or *after the room*, on the pad's sound as it
reaches the listener, straight and off the walls (the room's own reverb tail is shared by all pads and isn't put
through it). On a dry pad the two are the same. Effects are part of the instrument, so presets and songs keep them.
The test app sets them in the *Effects* section of the pad's settings on the Sounds tab; there is no touch-screen page
for them yet.

**Presets and songs.** The drum machine keeps its files in its internal memory, a folder (`memory` in the project
folder for the test app, `~/TotemDrum` on the drum machine, or `--memory FOLDER`). The first time, it is filled with
the built-in instruments and five rooms as presets, the default kit's samples (each also an instrument preset), and
the default song, which plays Rock Kick, Jazz Kick, Snare, Hi-Hat, Hand Drum, Tabla Dayan, Tabla Bayan and Headless
Double on pads 1-8. Presets and songs are JSON files:

```
memory/
  presets/instruments/   instrument presets: a calculated instrument or a sample, the pad's settings and its place in the room
  presets/rooms/         room presets
  samples/               the WAV files the instrument presets play
  sequences/             (not used yet)
  songs/<song>/          a saved song, laid out like the default song
  default song/          loaded at start
    song.json            which instrument file each pad plays, and the room file
    room.json
    instruments/         the song's own copy of each pad's instrument: "Pad 1 - Rock Kick.json"
    samples/             the samples they play, copied in
    sequences/           (not used yet)
```

A song is, for now, its 8 instruments and its room. Loading a preset onto a pad changes only the song: when the song
is saved, it gets its own copy of the instrument, with any changes, and the preset stays as it was. Nothing is written
until you press Save or Save As; Save on the default song changes what loads at start.

**The room.** Every pad starts in the room, in an arc 2 m in front of the listener. Positions are in metres: X to the
right, Y towards the front wall, Z up. The origin point is set from the middle of the floor, and the listener and the
pads from the origin point, so moving the origin moves them all, and a resized room keeps the origin where it was
relative to the middle of the floor. A pad's sound reaches the listener straight and off each of the six walls,
delayed and quieter with the distance, the echoes darker the softer the walls; the reverb of the whole room follows,
as long as the room's size and walls make it. With headphones it is heard through a modelled head (the far ear
later and in the head's shadow, the outer ear's echoes): sounds come from the left or right, in front or behind,
above or below. On speakers each path is panned. With *Allow outside* off, a point beyond the walls is heard and
drawn just inside them; on, it is heard through the wall, quieter and muffled. A pad that is dry goes straight to
the mix with its Pan. **Hi-hat:** the lowest third of its strip (shaded on the panel) is the pedal, with the foot resting on it: no finger
there is closed. A finger there lifts the foot, the higher the further: low in the third the cymbals are still pressed
together, a little over halfway up they just touch (half open, they sizzle), at the top they are open. Let go and
the foot drops back, closing them with a "chick", louder the higher it was. The rest of the strip is the cymbal, from
the bell to the edge. With the keyboard the bottom key lifts the foot halfway up the third (still closed, looser) while
the middle and top keys play; click higher up the pedal to open it. **Tambourine** (headed or headless, one or two rows
of jingles; the *Tambourines on 5-8* button puts all four on pads 5-8): move the touch pad side to side to shake it
(Shift + drag, so the click doesn't strike it), strike it to hit it with the other hand, low on the strip in the middle
(more skin, fewer jingles), high by the rim (more jingle). Hold the pad down to choke the jingles.
*Status* shows what the drum machine receives.
Use the Release build for playing: Debug is several times slower.

The keyboard and mouse wheel simulate the hardware buttons and jog wheel
(mapping table in `apps/test_app/KeyboardMapper.cpp`):

| Input        | Hardware control | Action                                                                  |
|--------------|------------------|-------------------------------------------------------------------------|
| Space        | Play             | Start the playhead from the beginning (count-in first if recording is armed) |
| Left Alt     | Pause            | Pause / resume from the same position; hold 1 s to stop all sounds      |
| Right Ctrl   | Record           | Recording on/off: immediate while playing, armed while stopped          |
| Right Alt    | Undo             | Undo everything recorded since the playhead last started/resumed (8 levels) |
| Q A Z, W S X, E D C, R F V, T G B, Y H N, U J M, I K , | Touch pads 1-8 | One finger each at the top, middle or bottom of the strip, like a click there. Hold for pressure. Combine keys and the mouse for several fingers at once |
| 1 - 8        | Pad buttons 1-8  | Sequencer / free play; in pad control and edit: choose a pad or page    |
| Numpad 1 - 5 | F1 - F5          | See above                                                               |
| Mouse wheel  | Jog wheel        | Change the current value by 1 per notch, Shift = 10 (tempo for now)     |

Stopping or pausing turns recording off. Sounds that are already playing keep ringing when the playhead stops.
The count-in is one bar. The metronome always clicks while recording, and during normal playback only if you
enable it.

## Command-line options (both apps)

```
--list            list audio APIs, output devices and MIDI inputs
--api NAME        audio API (wasapi, asio | alsa, jack)
--device TEXT     output device whose name contains TEXT. Without it, on Windows the output follows what
                  is plugged in: headphones, else a TV or monitor (HDMI), else the default
--rate HZ         sample rate (default 48000)
--buffer FRAMES   buffer size (default 128)
--periods N       number of buffers, ALSA (default 2)
--midi [TEXT]     open a MIDI input (notes 36-43 play pads 1-8, poly aftertouch = pad pressure)
--kit FOLDER      load WAV files from FOLDER onto pads 1-8, after the default song
--memory FOLDER   the internal memory: presets, songs, samples and the default song (default: memory in
                  the project folder; ~/TotemDrum on the drum machine)
```
