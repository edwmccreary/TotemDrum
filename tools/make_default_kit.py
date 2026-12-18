"""Generates the default drum kit: 8 WAV files, one per touch pad, synthesised from scratch.

Run from the project folder:  python tools/make_default_kit.py
Needs only Python itself. Change the numbers below and run it again to change the sounds.
"""

import math
import random
import struct
import wave
from pathlib import Path

RATE = 48000
OUT = Path(__file__).resolve().parent.parent / "assets" / "kits" / "default"
TAU = 2 * math.pi


def times(seconds):
    return [i / RATE for i in range(int(seconds * RATE))]


def sweep(seconds, start, end, speed, decay):
    """A sine that falls from `start` to `end` Hz: the body of kicks and toms."""
    out, phase = [], 0.0
    for t in times(seconds):
        phase += TAU * (end + (start - end) * math.exp(-t * speed)) / RATE
        out.append(math.sin(phase) * math.exp(-t * decay))
    return out


def noise(seconds, decay, seed):
    rng = random.Random(seed)
    return [rng.uniform(-1, 1) * math.exp(-t * decay) for t in times(seconds)]


def lowpass(x, hz, q=0.707):
    return biquad(x, hz, q, high=False)


def highpass(x, hz, q=0.707):
    return biquad(x, hz, q, high=True)


def biquad(x, hz, q, high):
    w = TAU * hz / RATE
    c, alpha = math.cos(w), math.sin(w) / (2 * q)
    b1 = -(1 + c) if high else 1 - c
    b0 = b2 = abs(b1) / 2
    a0, a1, a2 = 1 + alpha, -2 * c, 1 - alpha
    x1 = x2 = y1 = y2 = 0.0
    out = []
    for v in x:
        y = (b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0
        x2, x1, y2, y1 = x1, v, y1, y
        out.append(y)
    return out


def mix(*parts):
    """mix((gain, sound), ...)"""
    out = [0.0] * max(len(s) for _, s in parts)
    for gain, sound in parts:
        for i, v in enumerate(sound):
            out[i] += gain * v
    return out


def drive(x, amount):
    return [math.tanh(v * amount) / math.tanh(amount) for v in x]


def metal(seconds, decay, seed):
    """Six clashing square waves plus noise, high-passed: the classic drum machine cymbal."""
    tones = (263, 400, 421, 474, 587, 845)
    hiss = noise(seconds, 0, seed)
    raw = [sum(1 if (t * f * 1.6) % 1 < 0.5 else -1 for f in tones) / 6 + 0.5 * n for t, n in zip(times(seconds), hiss)]
    shaped = highpass(highpass(raw, 7000), 7000)
    return [v * math.exp(-t * decay) for v, t in zip(shaped, times(seconds))]


def save(name, sound, peak):
    fade = int(0.01 * RATE)  # end in silence, without a click
    for i in range(fade):
        sound[-1 - i] *= i / fade
    scale = peak / max(abs(v) for v in sound)
    OUT.mkdir(parents=True, exist_ok=True)
    with wave.open(str(OUT / f"{name}.wav"), "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(RATE)
        f.writeframes(b"".join(struct.pack("<h", round(v * scale * 32767)) for v in sound))
    print(f"{name}.wav  {len(sound) / RATE:.2f} s")


def snare(seconds, body, body_decay, wires, wires_decay, low, seed):
    tone = mix((1.0, sweep(seconds, 330, 190, 60, body_decay)), (0.5, sweep(seconds, 480, 330, 60, body_decay * 1.4)))
    rattle = lowpass(highpass(noise(seconds, wires_decay, seed), 1200), low)
    return mix((body, tone), (wires, rattle))


# The file names sort in pad order.
save("1 Hard Kick", drive(mix((1.0, sweep(0.6, 280, 50, 38, 6.5)),
                              (0.5, highpass(noise(0.02, 300, 1), 1500))), 2.5), 0.95)
save("2 Soft Kick", mix((1.0, sweep(0.6, 120, 46, 28, 7.5)),
                        (0.05, lowpass(noise(0.03, 150, 2), 1500))), 0.80)
save("3 Hard Snare", drive(mix((1.0, snare(0.45, 0.8, 18, 1.1, 13, 12000, 3)),
                               (0.8, highpass(noise(0.01, 400, 4), 3000))), 1.8), 0.90)
save("4 Soft Snare", snare(0.40, 0.5, 24, 0.7, 17, 6000, 5), 0.60)
save("5 High Tom", drive(mix((1.0, sweep(0.9, 290, 170, 22, 5.5)),
                             (0.15, lowpass(noise(0.05, 80, 6), 4000))), 1.3), 0.85)
save("6 Low Tom", drive(mix((1.0, sweep(1.2, 170, 88, 18, 4.2)),
                            (0.15, lowpass(noise(0.06, 70, 7), 3000))), 1.3), 0.90)
save("7 Closed Hihat", metal(0.18, 38, 8), 0.60)
save("8 Open Hihat", metal(1.40, 4.0, 9), 0.60)
