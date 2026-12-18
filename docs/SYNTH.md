# Percussion synthesizer

A pad plays either a sample or an *instrument*: a small diagram of nodes that calculates how a struck object
vibrates. Nothing in it is recorded. Finger position, velocity, pressure, side motion and resting fingers act on the
calculation itself, so they change the sound the way they would on a real drum.

## Nodes

| Group | Nodes |
|---|---|
| What the player does | Strike, Finger, Resting Hand, Pressure, Side Motion |
| Moving values | Random, LFO, Envelope |
| Things that touch | Striker, Muting Hand, Force Input |
| Things that vibrate | Head (drum skin), Bar (marimba), Tube (air in a shell or tube), Noise |
| Sound shaping | Filter, Drive, Output |

`SynthPatch.cpp` lists every node's settings, ranges and units. There are four kinds of link:

| Link | Meaning | Example |
|---|---|---|
| Trigger | a strike sets something off | Strike → Striker |
| Control | a changing value moves a setting. **Every** setting can be moved, by any number of links | Pressure → Head pitch |
| Contact | something touches something | Striker → Head |
| Sound | audio | Head → Tube → Output |

`canConnect()` refuses links that make no sense and says why, so an editor can show the reason. Limits per instrument:
16 nodes, 48 links, 8 settings per node (one per touch strip), 4 things touching one Head or Bar. Links can't form a circle.

## How it works

* **Head and Bar** are calculated as *modes*: the separate ways an object can vibrate, each with its own frequency and
  decay. A Head has 96 (from the equations of a round membrane), a Bar 8. Where you strike decides how strongly each
  mode is excited. `Centre` sets which point of the strip is the middle.
* **Striker** is a small weight thrown at the surface. The push between the two is calculated sample by sample, so a
  harder striker or a faster strike gives a shorter contact and a brighter sound. `Edge` makes strikes harder and
  narrower away from the centre, as a hand does.
* **Muting Hand** takes energy out of the modes that move where it lies. A finger on a spot that a mode doesn't move
  leaves that mode ringing.
* **Tension** raises the pitch while the skin swings widely, so hard strikes start sharp and settle.
* **Force Input** is for the electronic mallet: `Engine::process()` takes a force signal in newtons per pad.
* A pad has one instrument that keeps ringing, and new strikes add to it.

**The late finger position.** The touch strip reports where the finger is several milliseconds after the strike. The
strike sounds at once with the last known position. When the new position arrives within 25 ms, the modes are
corrected to what they would have been. Only the hardness that `Edge` gave the strike can't be corrected.

## Touch pads

* The finger that lands together with a strike is the striking finger. Fingers that land without one, or were there
  before, are the resting hand (`DrumMachine::strikeLanded`).
* Finger position and size and the resting hand are recorded with the notes, as control channels 16-19.
* The notes belong to the pad, so changing its sound keeps them.

## Code

| File | Contents |
|---|---|
| `engine/synth/SynthPatch.h` | The editable diagram, the list of nodes, the link rules |
| `engine/synth/SynthProgram.h` | A patch made ready to play (`compilePatch`) |
| `engine/synth/PercussionSynth.h` | The instrument on each pad. `PadRack.h` chooses between it and the sampler |
| `engine/src/synth/ModeTable.cpp` | Vibration modes of a membrane and a bar |
| `engine/src/synth/ModalBody.cpp` | Head and Bar |
| `engine/src/synth/Nodes.cpp` | All other nodes |
| `engine/src/synth/Presets.cpp` | Hand drum and marimba |

An edited patch is compiled on the control thread and swapped in. It takes over the state of the old one, so edits can
be heard while the instrument rings.

## Speed

`totem_synth_lab` measures it, and `totem_synth_lab FOLDER` also writes demo WAV files. On the development laptop
(i5-1135G7, release build) 8 hand drums take 3.7% of one core and 8 marimba bars 0.9%.

## Stages

1. **Done:** the engine, hand drum, marimba.
2. Tabla (dayan and bayan as separate instruments) and snare.
3. Tambourine.
4. Hi-hat and crash.
5. The node editor on the touch display.
