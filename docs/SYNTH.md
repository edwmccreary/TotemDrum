# Percussion synthesizer

A pad plays either a sample or an *instrument*: a small diagram of nodes that calculates how a struck object
vibrates. Nothing in it is recorded. Finger position, velocity, pressure, side motion, resting fingers and fingers
dragged along the strip act on the calculation itself, so they change the sound the way they would on a real drum.

## Nodes

| Group | Nodes |
|---|---|
| What the player does | Strike, Finger, Resting Hand, Pressure, Side Motion, Pedal, Scrape |
| Moving values | Random, LFO, Envelope |
| Things that touch | Striker, Muting Hand, Force Input, Stop (the bottom cymbal of a hi-hat), Scraper |
| Things that vibrate | Head (drum skin), Bar (marimba), Cymbal, Tube (air in a shell or tube), Noise, Rattle (snare wires), Jingles (a tambourine's) |
| Sound shaping | Filter, Drive, Swing (a cymbal rocking on its stand), Output |

`SynthPatch.cpp` lists every node's settings, ranges and units. There are four kinds of link:

| Link | Meaning | Example |
|---|---|---|
| Trigger | a strike sets something off | Strike → Striker |
| Control | a changing value moves a setting. **Every** setting can be moved, by any number of links | Pressure → Head pitch |
| Contact | something touches something | Striker → Head |
| Sound | audio | Head → Tube → Output |

`canConnect()` refuses links that make no sense and says why, so an editor can show the reason. Limits per instrument:
16 nodes, 48 links, up to 32 settings per node (the edit pages show 8 at a time, on as many pages as it takes), 4 things touching one body. Links can form a circle only
through a Control link: the nodes are calculated in the order the other links give, and a Control link coming back
from a node calculated later reads its value from the block before (16 samples, a third of a millisecond). The
hi-hat's top cymbal rocking onto the bottom one is such a circle.

## How it works

* **Head, Bar and Cymbal** are calculated as *modes*: the separate ways an object can vibrate, each with its own
  frequency and decay. A Head has 96 (from the equations of a round membrane), a Bar 8, a Cymbal 96 (a thin plate, free
  at the edge, held at the bell: its overtones are dense and not in tune with each other). Where you strike decides how
  strongly each mode is excited. `Centre` sets which point of the strip is the middle; on a Cymbal it is the bell, and
  the strip runs out to the edge.
* **Striker** is a small weight thrown at the surface. The push between the two is calculated sample by sample, so a
  harder striker or a faster strike gives a shorter contact and a brighter sound. `Edge` makes strikes harder and
  narrower away from the centre, as a hand does.

  **Stick bounce.** With `Hand` at 1 (down near the head: the Finger's `Down` output is linked there, 1 while a finger
  is on the strip) the striker is a stick in a hand. Its tip swings about the fulcrum, pulled into the head by its own
  weight and the hand, so after a strike it falls back and hits again, slower each time and quicker, like a dropped
  ball, until it lies on the head. Nothing sets how long: it comes from the strike's `Speed` (a harder hit bounces
  back higher and goes on longer), the head and `Damping` (each landing takes energy out), and:
  `Grip` (0 = loose: it swings freely and bounces on, 1 = tight: the swing is held back and it doesn't bounce; 0.6 on
  the stick instruments: a hit with the finger left down bounces a couple of times) and `Press` (link Pressure here:
  pressing is the fulcrum coming nearer the head, so the bounces get shorter and faster, a buzz, and the stick is
  pressed into the head when it settles). Lifting the finger lifts the hand (`Hand` 0): the stick is carried away and
  stops. A finger landing without a strike lays the stick on the head, quietly. `Drag` (link Scrape Amount here):
  dragged, a loose stick catches on the head and hops along it; a firm one stays down and scrapes. The `Lift` output
  is how much of the time the stick is off the head; linked to its Scraper's `Lift`, the stick scrapes only while it
  touches. `Height` is how high its tip is, in metres. At `Hand` 0 (the hand drums, tablas, tambourines, marimba,
  which don't link it) the striker is thrown once and flies off, as before.
* **Muting Hand** takes energy out of the modes that move where it lies. A finger on a spot that a mode doesn't move
  leaves that mode ringing.
* **Tension** raises the pitch while the skin swings widely, so hard strikes start sharp and settle.
* **Overtones** moves a Head's modes from those of a plain skin (0) to whole multiples of the pitch (1), as the loaded
  patch of a tabla does.
* **Rattle** buzzes as loud as the sound linked into it is above its `Gap`, so snare wires follow the skin: they stop
  when a hand mutes it.
* **Cascade**, **Wash decay** and **Wander** (Cymbal only, experiments) make a hard hit less like a bell, as a real
  cymbal's nonlinear vibration does. `Cascade`: the modes below 8 times the pitch give energy away, faster the harder
  they ring, and it arrives in the higher modes as noise (the total stays the same); the low modes are then heard much
  quieter, since a thin plate's low modes hardly radiate: they hold the energy and feed the high ones. The high modes
  ring too long and too narrowly to blend the noise, so it would come out as tones; two ways to widen them:
  `Wash decay` limits how long they ring (heard louder the sooner they die), `Wander` makes their pitches drift a
  little. The *Hi-Hat* and the crashes use Cascade and Wash decay.
* A **Cymbal** has two sound outputs: `Sound`, the wash (its modes from 8 times its pitch up, where the Cascade's
  noise goes: the crash and the sizzle), and `Tone`, the low modes, which ring as notes. Together they are the whole
  cymbal. Each can go to an Output of its own, for its own level and pan (on the edit pages an Output hearing a Tone
  is called *Tone*: Tone Level, Tone Pan), or through its own Filter or Drive first. The hi-hat and the crashes send
  their Tone to its own Output, 6 dB (half as loud) below the rest: turn Tone Level down to hear only the crash and
  sizzle. The tone rings on after the wash has faded (the low modes hold the energy), so it is what is left at the
  end of a long ring. The crash's bell, a Cymbal of its own, sends both of its outputs on at its own level. Once the cymbal is quiet, the noise fades twice as
  fast (in dB) as the low modes that feed it, so for a long wash the low modes need a long `Decay` (the crashes:
  14 and 25 s) and a gentle Cascade. (An earlier `Coupling`, a cheap von Kármán plate, is in the git history: it
  gathered the energy into single modes instead of spreading it.) `totem_synth_lab FILE.wav hihat SETTING VALUE ...`
  renders the hi-hat demo with other cymbal settings.
* **Stop** is something the body rests on or clashes with: the bottom cymbal of a hi-hat. `Open` sets the gap to it,
  as the rod moves: 0.6 just touching, 1 `Gap` apart, evenly between; below 0.6 it presses in, up to 0.2 mm at 0. It
  travels there at most at `Speed`. Closing fast, the two clap together (the "chick"): carried by their weight, they
  press on past where the foot puts them, as far as the speed they meet at takes them (0.15 mm at 1 m/s), so a foot
  falling onto the pedal chicks as hard as it falls. Nearly closed, a ringing cymbal beats against it (its `Clash`
  output, linked to a Rattle, is the sizzle; a clash under a thousandth of a newton counts as none); pressed, it holds
  the cymbal and chokes it (`Damping`). It lets go gently, so opening makes next to no sound. Pressed when the pad goes
  quiet, it stays pressed and the cymbal keeps the shape it is held in, so a closed hi-hat (the foot resting on its
  pedal) lets the pad sleep, and wakes without a chick.
  `Cup` is the air between the two cymbals as they come together: it grows steeply as the gap closes below about a
  millimetre (as 1 / (1 + (gap / 0.7 mm)^3), squeezing air out of a gap being that much harder the narrower it is), and
  at 0 there is none. Three things happen in the Cymbal it touches: the air squeezed out of the gap damps the low,
  round modes most (they pump the most air), so the tone dies first and it all gets shorter; the half of the sound
  that comes off the cymbal's underside is trapped, rings in the air between them (two resonances at 1.35 and 2.8
  times the pitch: for 14" hats at 420 Hz the air layer's first two modes, around 570 Hz and 1.2 kHz) and leaks out
  through the slit at the rim, muffled; and the bottom cymbal stops that underside sound cancelling the top side's,
  so the lows come out fuller. Together: darker, shorter, boxier. `Tilt` brings the cymbal's rim down towards it by
  that many mm (link a Swing's `Drop` here). Its `Gap` output is the gap now, 0..1 for 0..20 mm (0 when touching).
* **Pedal** is the foot on a hi-hat pedal. It rests there, holding the pedal down (its `Down` output 1); a finger on
  the lowest part of the strip (`Zone`, a third by default) lifts it, the higher the further. An instrument with a
  Pedal node has its strip split: `DrumMachine` sends the finger there as how far it lifts the foot (0 = no finger, just
  above 0 at the bottom of the zone, 1 at the top), and the rest of the strip as if it were the whole strip. The foot
  follows the finger at once; let go, it falls back under its own weight, faster and faster, all the way down in
  `Drop` (0.12 s). `Down` is the rod's place, linked to the Stop's `Open`: the finger lifts it along a curve, so the
  bottom 60% of the zone presses the cymbals together less and less, and above that most of the zone is near closed,
  where half open sizzles. A strike that lands on the pedal plays nothing else; the pedal makes its own sound.
* **Jingles** are a tambourine's: pairs of thin discs on pins in slots round the frame (`Slots` per row, 1 or 2
  `Rows`, the second row between the first one's slots). The hand holds the frame (`Hand`, moved by side motion); the
  frame follows it like a mass on a soft spring (a wrist). Along their pins the discs are free, but they grip them a
  little: so they stay put while the frame moves gently, and are left behind when it speeds up or slows down quickly.
  They clash with each other and with the ends of their slot (`Gap` apart); each clash rings both discs (two tones
  each, near `Tone`, a little different for every disc, ringing for about `Ring`) and adds a short scrape of noise. A
  disc lying against something rings shorter. A strike throws the frame at `Jolt`. `Choke` is fingers holding the
  jingles: they hardly move and ring short. Side motion wakes a pad that has gone quiet, and `DrumMachine` sends a
  tambourine's side motion whether it was struck or not (and shows that pad on the main screen). Sound linked into
  Jingles is a force in newtons on the frame: a Scraper's `Slip` linked there shakes it.
* **Swing** is a cymbal rocking on its stand after a hit. A strike (a Trigger link) tilts it by up to `Kick` degrees,
  the more the harder it is hit and the nearer the edge (`Position`, linked from the Finger: at the bell it hardly
  moves); it rocks `Rate` times a second until it settles (`Decay`). The stand is a little stiffer one way than the
  other, so it wobbles: the lean towards you grows and shrinks slowly. The cymbal's sound is linked through it and
  swells as its face turns towards you and fades as it turns away, the highs most (a plate much wider than their
  wavelength beams them out of its face), by as much as `Depth` says (0: not at all). `Hold` is a hand holding the
  cymbal (linked from Pressure): it stops rocking, and hits hardly move it. Its `Tilt` output is how far it leans
  towards you (1 = 30 degrees), to link to anything or to draw. Its `Drop` output is how far its rim dips at the
  lowest point (`Radius` times the tilt), 0..1 for 0..20 mm. With `Clash` on, its rim can't dip below `Gap` mm: it
  bounces off what is there, keeping 60% of its speed, and in that block `Drop` also says how far it would have gone
  on, the hit the Stop feels. At a `Gap` of 0 it is held flat, Clash on or off. On the hi-hat, the Stop's Gap output
  is linked to the Swing's Gap and the Swing's Drop to the Stop's Tilt: with Clash on (it is off in the preset), a
  rocking top cymbal clashes on the bottom one on one side, once a rock, when the hats are close enough; closed, it
  is held.
* **Scrape** is a finger pressed on the strip and dragged along it: `Amount` (0 = not moving .. 1 = as fast and firm as
  it goes) and `Position` (where that finger is). Like every input it can be linked to any setting.
* **Scraper** is something dragged over the body: a fingertip, a stick, a brush. The surface is rough, so it is knocked
  by one grain after another, and each knock pushes the body where it touches. The Scrape node's Amount is linked to its
  `Drag` and its Position to its `Position`. `Level` sets how loud the scraping is (0: silent, for an instrument that
  shouldn't scrape); `Grain` how many grains go by a second at the fastest drag (low: separate ticks, high: a smooth
  hiss); `Hardness` how sharp each knock is; `Width` the touching part (a wide one can't push waves narrower than
  itself); `Ridges` spaces the grains evenly, as a cymbal's lathed grooves do, so the knocks make a pitch that rises
  with the speed. As it moves, the modes that move where it is are pushed: at the centre of a skin only the round ones,
  off-centre others too. That is grit.

  `Stickiness` is the other way to scrape: stick-slip, a wet thumb or a bow (0: none, it slides smoothly). The fingertip is
  springy (`Hardness`: soft as a thumb .. hard as a stick) and is dragged along. While it sticks, its spring stretches
  and pulls the surface with it, until the pull is more than the friction holds (more `Stickiness`, or pressing harder, holds
  more); then it slips, rubbing less the faster it slides, and sticks again when it has caught up. Each slip is a
  jerk on the body. A soft tip slips 10-20 times a second (a tambourine's thumb roll), a medium one 40-60, a hard one
  hundreds; the faster the drag, the quicker. On a bar or a skin the slips lock onto one of its modes and it sings or
  squeals at that pitch, like a bowed marimba bar. `Level` is only the grit: at `Level` 0 and some `Stickiness` there is
  stick-slip only. The force of the slips is also the `Slip` sound output (newtons), to shake something else with.
  `Lift` (0 = on the surface .. 1 = off it) takes the grit and the friction away: a stick's `Lift` output is linked
  here. (Files saved when `Stickiness` was called `Grip` still load.)
* **Force Input** is for the electronic mallet: `Engine::process()` takes a force signal in newtons per pad.
* A pad has one instrument that keeps ringing, and new strikes add to it.

**The late finger position.** The touch strip reports where the finger is several milliseconds after the strike. The
strike sounds at once with the last known position. When the new position arrives within 25 ms, the modes are
corrected to what they would have been. Only the hardness that `Edge` gave the strike can't be corrected.

## Instruments

| Instrument | Played like this |
|---|---|
| Hand drum | Centre deep, edge bright and slappy. Resting fingers mute; pressing raises the pitch a little. A finger dragged over it: a soft rub |
| Marimba | One note per pad; F3 + strip sets it |
| Tabla dayan | Na: strike near the end of the strip with a finger resting halfway. Tin: strike the open skin with a finger resting. Tun: strike the middle, nothing resting |
| Tabla bayan | Low and booming. Press the pad after striking to bend the pitch up (up to 7 semitones); a flat slap with the hand left down is Ke. Dragging the heel of the hand across it rubs it and bends the pitch up too (about 3 semitones at the fastest: the link from Scrape Amount to Head Pitch; set it to 0 for no bend) |
| Rock kick | 22", a pillow inside, a port in the front head: a short, punchy low thump (about 55 Hz) and a beater click. The strip is where the beater lands: bottom = dead centre, top = towards the rim (the pillow lies there, so it changes little). Press the pad to bury the beater: the harder, the shorter. With the finger left down the beater may bounce back off the head (Striker `Grip` 0.7: a relaxed foot is lower) |
| Jazz kick | 18", open, both heads whole: higher (about 80 Hz), tonal, rings on through the front head. Off-centre brings out the head's overtones; pressing buries the beater and chokes it |
| Snare | Stick on the top skin, wires buzzing underneath. Brighter towards the rim. Drag a finger over it for a brush sweep: a fine hiss, and the wires answer it. Leave the finger down after a hit and the stick bounces a couple of times (Striker `Grip` lower for more, a buzz when the pad is pressed); lift it for a clean stroke |
| Tambourine, Tambourine Double | 10", a skin, one or two rows of brass jingles. Move the pad side to side to shake it: gently does nothing, the faster, the more the jingles crash. Strike it to hit it: low on the strip in the middle (the skin's thump, few jingles), high by the rim (bright, more jingle). Press the pad to choke the jingles. Drag a finger over it for a thumb roll: the thumb sticks and slips, and each slip shakes the jingles (the link from the Scraper's Slip to the Jingles) |
| Headless Tambourine, Headless Double | A plastic ring with a handle and steel jingles (brighter, ringing longer). The same playing; a hit knocks the frame |
| Thin Crash, Medium Crash | (Tone Level on the first edit page, as on the hi-hat.) 16" thin (quick, darker, shorter) and 18" medium (brighter, louder, a longer wash). The strip runs from the bell (the bottom) to the edge (the top). The bell is a clear, darker ping that rings on (a small Cymbal of its own, struck by a second stick that only strikes hard near the bottom of the strip); out on the bow, a ping with some wash; at the edge the stick's shoulder catches it, harder and wider, and the full crash blooms. Press the pad to grab it: lightly, fingertips on the bow dull it; harder, the hand moves out and grabs the edge and chokes it, the bell too, and stops it rocking. A hit rocks it on its stand (Swing), more at the edge: the wash swells and fades as it leans towards you and away. Dragged: the stick's tip over the grooves |
| Hi-hat | (Tone Level on the first edit page: the cymbal's tone, apart from the wash and sizzle.) Lowest third of the strip: the pedal. The foot rests on it: no finger is closed, a short "tsk". A finger there lifts the foot: at the bottom of the third the cymbals are still pressed together, looser the higher; a little over halfway up they just touch (half open, sizzling); at the top, open, ringing. Let go and the foot drops back: the cymbals close with a "chick", louder the higher it was lifted. Slide the finger down fast for a sharper chick. As the cymbals come together the air between them cups the sound (the Stop's `Cup`, halfway): darker, shorter, boxier. Above the pedal: the stick, from the bell to the edge. A hit rocks the top cymbal a little on its clutch: held between the felts, half a degree at the edge, six times a second, still within half a second; its sound swells a little as it leans. Closed, it is held. (The Swing's `Clash` is off: on, a half open hat's rim would come down on the bottom cymbal on one side, once a rock.) Dragged above the pedal: the stick's tip over the grooves, a metallic zip that rises with the speed |

Every instrument scrapes when a finger is dragged over it; the others quietly: the dayan (smooth patch, rougher
skin), the tambourines (a thumb on the skin; a fingernail on the headless ones' plastic ring), the marimba (smooth
rosewood) and the kicks (a felt beater, hardly anything). Each one's Scraper `Level` sets how much. Most also stick
and slip a little (`Stickiness`): the marimba most (a bar that sings at its own pitch when dragged slowly), the bayan, the
hand drum and the headless tambourines' ring less, the dayan, hi-hat and crashes a touch; the snare and kicks not at all.

These are calculated, not copied from recordings: change them by ear.

## Touch pads

* The finger that lands together with a strike is the striking finger. Fingers that land without one, or were there
  before, are the resting hand (`DrumMachine::strikeLanded`).
* Finger position and size and the resting hand are recorded with the notes, as control channels 16-19. A note played
  in pad control mode also records its pitch, or its value of the chosen setting as control 20 (`kLevelControl`). The
  pedal is control 21 (`kPedalControl`, how far the finger lifts the foot); like the resting hand it stays put between
  notes, and let go (0) the foot drops back. So does a scrape, controls
  22 and 23 (`kScrapeControl`, `kScrapePositionControl`), as it needs no strike, and a finger on the strip above the
  pedal, control 24 (`kFingerDownControl`: the hand down near the head, for the stick bounce; not sent while note
  repeat is on).
* **Scraping.** Any finger on the strip, striking or resting, that is dragged fast enough scrapes the pad; the fastest
  one counts (`DrumMachine::updateScrape`). `ScrapeTracker` measures each finger's speed from the positions the strip
  reports: a finger lying still wanders a little, so movements under 0.4 % of the strip don't count; slower than 0.3
  strip lengths a second doesn't scrape, 4 is the fastest. A finger pressing lightly scrapes half as much as one
  pressing hard. The strip reports a finger only when it moves, so the scrape is let go of 40-80 ms after the last
  movement. Not on the pedal, in edit mode, or while note repeat is on (then a moving finger sets the repeat speed).
* On the hardware the strip may report a finger a few milliseconds after its strike. A strike that comes first plays
  the hi-hat before it is known that the finger landed on the pedal; the test app sends the finger first.
* The notes belong to the pad, so changing its sound keeps them.

## Code

| File | Contents |
|---|---|
| `engine/synth/SynthPatch.h` | The editable diagram, the list of nodes, the link rules |
| `engine/synth/SynthProgram.h` | A patch made ready to play (`compilePatch`) |
| `engine/synth/PercussionSynth.h` | The instrument on each pad. `PadRack.h` chooses between it and the sampler |
| `engine/src/synth/ModeTable.cpp` | Vibration modes of a membrane, a bar and a cymbal |
| `engine/src/synth/ModalBody.cpp` | Head, Bar and Cymbal |
| `engine/src/synth/Jingles.cpp` | Jingles |
| `engine/src/synth/Nodes.cpp` | All other nodes |
| `app_core/ScrapeTracker.h` | How fast a finger moves along the strip, and how much that scrapes |
| `engine/src/synth/Presets.cpp` | Hand drum, marimba, tabla dayan and bayan, rock and jazz kicks, snare, hi-hat, crashes, tambourines |
| `engine/Room.h`, `engine/src/Room.cpp` | The room the pads are heard in: where things stand, the echo paths, the sound |

## The room

Each pad either stands in the room or is dry. A dry pad goes to the mix as before, panned by its Pan. A pad in the room
sends its sound, unpanned (the Output node's Pan is ignored too), to its own bus, and `Room` renders it:

* **Straight and off each wall.** Seven paths per pad: straight, and one off each of the six walls (the image-source
  method: an echo seems to come from the pad's mirror image in that wall). Each is delayed by its length at 343 m/s,
  quieter with the distance (1/r, nothing closer than 0.5 m), an echo also by how much the wall gives back (Bounce),
  darker the softer the walls (Tone) and the further it went (the air).
* **The reverb.** A feedback delay network of 8 lines as long as the sound takes to cross the room (its mean free
  path), losing as much each pass as the walls soak up, so it dies away in the room's echo time (Eyring's formula),
  and its highs faster the softer the walls. It hears each pad once the sound has crossed the room, as loud as the
  room's reverberant sound would be.
* **Headphones.** Each path reaches the two ears through a modelled head (Brown and Duda's): the far ear later
  (Woodworth's formula, up to 0.66 ms) and in the head's shadow (a shelf that takes out the highs); the straight sound
  also gets the outer ear's echoes, which move with the height it comes from. From behind it is darker.
* **Speakers.** Each path is panned (equal power) by where it comes from; from behind it is a little darker.
* **Through a wall.** With *Allow outside* on, a pad on the other side of the walls from the listener is heard
  through them: quieter (less through harder walls), muffled, without the echoes.
* **Moving.** A change of place glides (a delay changes by at most 5 % a sample), so moving things never clicks.

8 pads in the room, all sounding all the time, take 4.2% (speakers) and 4.6% (headphones) of one core on the desktop
PC; a pad that has been quiet longer than its longest path costs nothing.

An edited patch is compiled on the control thread and swapped in. It takes over the state of the old one, so edits can
be heard while the instrument rings.

## Speed

`totem_synth_lab` measures it, and `totem_synth_lab FOLDER` also writes demo WAV files. On the development laptop
(i5-1135G7, release build) 8 pads take 3.5-4.1% of one core with the hand drum, tabla or snare, 0.9% with the
marimba, and 6.7% with closed hi-hats (the most work: the cymbals touch all the time). The kicks were measured on
the desktop PC: about 9-10% (rock) and 8% (jazz) for 8 pads; tambourines shaken all the time on the desktop: 7-9%
with one row of jingles, 11-14% with two. All 8 pads scraped all the time, as fast as it goes, add about 3-5% (desktop
PC): the hand drum, tabla and snare 8-10%, the kicks 11-13%, the hi-hat 13%, the tambourines 7-19%, the marimba 2.5%
(with stick-slip). The crashes: 9% for 8 pads, 12-13% scraped (desktop PC). The hi-hat with its swing and cupped air:
10% for 8 pads, 14% scraped (desktop PC).
Each instrument also gets a `NAME - scraped.wav` demo: dragged slowly, then faster; swept as a brush; dragged over a hit.

## Stages

1. **Done:** the engine, hand drum, marimba.
2. **Done:** tabla (dayan and bayan as separate instruments) and snare.
3. Tambourine: **done** (headed and headless, one or two rows of jingles).
4. Hi-hat, kicks (rock and jazz) and crashes (thin 16" and medium 18"): **done.**
5. The node editor on the touch display.

Scraping (a finger dragged along a pressed pad): grit and stick-slip **done** on every instrument.
