# Hardware

Status: the display and the touch strips are chosen. The pad sensors and the microcontroller are **suggestions**: build
one test pad before buying parts for eight.

```
 8 Trill Bars ------- I2C -------------------\
 display ------------ HDMI + USB (touch) -----> Raspberry Pi 5 ---> audio interface
 8 piezos, 16 FSRs,                          /
 8 Hall sensors, ---> Teensy 4.1 --- USB ---/
 13 buttons
```

## Display: Adafruit 2354 (7", 800x480, resistive touch)

This is a bare panel and can't be connected to the Pi directly. Use the **Adafruit 2219** board (TFP401 HDMI decoder
with USB touch): HDMI carries the picture, and the touch layer appears as a USB mouse.

* Don't use the Pi's parallel display mode (DPI) instead. It takes over most of the GPIO pins, including the I2C pins
  that the Trill Bars need.
* The touch layer is resistive: it follows one finger at a time (no pinch or two-finger gestures) and needs a light press.
* The backlight draws 125-150 mA. Adafruit's own assembled 7" version (2407) draws about 600 mA in total, so feed
  the display from the power supply or make sure the Pi's USB budget allows it.

## Processor: the Raspberry Pi 5 is enough

8 calculated hand drums playing at once take 3.7% of one core on the development laptop. The Pi 5 is slower: allowing
3 to 4 times as much gives about 15% of one of its four cores. That is an estimate until `totem_synth_lab` has run on
a real Pi. The cymbals planned later need more, but there is ample room, so no extra processor is needed.

* Fit the **Active Cooler**. A hot Pi slows itself down, which would cause dropouts.
* Use the official **27 W supply**, which also powers the USB devices.
* The 4 GB model is plenty.

## Touch strips: Bela Trill Bar x 8

Connected to the Pi by I2C. Addresses and bus speed: see "Hardware notes" in [ARCHITECTURE.md](ARCHITECTURE.md).

## Pad sensors (per pad)

| Measures | Suggested part | Why |
|---|---|---|
| Strike velocity | Piezo disc, 20-27 mm | Reacts at once to impact. It can't measure steady pressure, so it needs a partner |
| Pressure, and whether the pad is still held | 2 x Interlink FSR 402, one under each end, wired in parallel | One sensor in the middle would read differently along a 101 mm strip; two ends even that out |
| Side to side | TI DRV5055 linear Hall sensor + small magnet on the moving part | No contact, so no wear or friction to fight the spring. Output rests at half the supply, the natural centre |

Circuit notes:

* A piezo can produce far more than 3.3 V when hit hard. **Each one needs protection** before the microcontroller:
  a resistor of about 1 MOhm across it, a series resistor, and a clamp diode pair (such as a BAT54S) to 3.3 V and ground.
* Each FSR pair forms a voltage divider with a fixed resistor. 10 kOhm is a starting point.
* Start with the least sensitive DRV5055 version that still gives a good range (A3 or A4) and adjust the magnet
  distance. Keep the magnets of neighbouring pads far enough apart not to influence each other.
* Mount the piezo on soft foam so hits on one pad don't shake the others. The firmware should also ignore a piezo
  whose own FSR sees no press.

## Microcontroller: Teensy 4.1

The Pi 5 has no analog inputs, and this design needs 24 of them: 8 piezo + 8 pressure + 8 side to side.

* 600 MHz, 18 analog inputs, and fast USB to the Pi.
* Connect the 8 piezos directly, since they need the fastest scanning. Put the 16 slower signals through one
  **CD74HC4067** 16-channel multiplexer into a single further input.
* The 13 buttons use ordinary digital pins.
* Its pins are **not** 5 V tolerant, so run every sensor from 3.3 V.

A Raspberry Pi Pico is cheaper, but has only 3 easily usable analog inputs. The piezos would then have to share a
multiplexer too, or need separate converter chips.

The Teensy would detect strikes and send finished events (strike, pressure, release, side, button) to the Pi over USB.
`PiControlSurface` would turn those into the same `ControlEvent`s that the test app already produces. Neither the
Teensy program nor the Pi's side of that link is written yet.
