#!/usr/bin/env python3
# Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
# Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
"""Synthesises the table's sounds (mono 16-bit 44.1 kHz WAV) into assets/sounds:

  snap.wav   pieces pressed together: a soft, low knock of card on wood (no click)
  done.wav   the puzzle finished: three quiet plucked notes
  open.wav   the box lid lifted: a soft brush of card

They're kept quiet and dull on purpose: heard hundreds of times in a sitting. (The game scales them by fSoundVolume.)

Usage: python3 tools/make_sounds.py
"""
import math, os, random, struct, wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "assets", "sounds")
RATE = 44100


def write(name, samples, gain=0.8):
    peak = max(1e-9, max(abs(s) for s in samples))
    data = b"".join(struct.pack("<h", int(max(-1.0, min(1.0, s / peak * gain)) * 32000)) for s in samples)
    os.makedirs(OUT, exist_ok=True)
    with wave.open(os.path.join(OUT, name + ".wav"), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(data)
    print("wrote", name, f"{len(samples) / RATE:.2f}s")


def bandpass(xs, f0, q):
    """RBJ biquad band-pass."""
    w0 = 2 * math.pi * f0 / RATE
    alpha = math.sin(w0) / (2 * q)
    b0, b1, b2 = alpha, 0.0, -alpha
    a0, a1, a2 = 1 + alpha, -2 * math.cos(w0), 1 - alpha
    y, x1, x2, y1, y2 = [], 0.0, 0.0, 0.0, 0.0
    for x in xs:
        v = (b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0
        x2, x1, y2, y1 = x1, x, y1, v
        y.append(v)
    return y


def noise(sec, seed):
    rng = random.Random(seed)
    return [rng.uniform(-1, 1) for _ in range(int(sec * RATE))]


def lowpass(xs, fc):
    a = math.exp(-2 * math.pi * fc / RATE)
    y, v = [], 0.0
    for x in xs:
        v = (1 - a) * x + a * v
        y.append(v)
    return y


def env(n, attack, decay):
    return [min(1.0, i / max(1, attack * RATE)) * math.exp(-i / (decay * RATE)) for i in range(n)]


def main():
    # snap: a muffled knock: a low body with a breath of card, everything above ~1.5 kHz rolled off
    n = noise(0.09, 2)
    card = [a * b for a, b in zip(bandpass(n, 700, 1.2), env(len(n), 0.002, 0.010))]
    body = [math.sin(2 * math.pi * 150 * i / RATE) * min(1.0, i / (0.002 * RATE)) * math.exp(-i / (0.018 * RATE)) for i in range(len(n))]
    write("snap", lowpass(lowpass([a * 0.35 + b for a, b in zip(card, body)], 1500), 1500), 0.32)
    # open: a cardboard lid brushed off, no tap
    n = noise(0.30, 3)
    slide = [a * b for a, b in zip(bandpass(n, 600, 0.7), [math.sin(math.pi * min(1, i / (0.3 * RATE))) ** 2 for i in range(len(n))])]
    write("open", lowpass(slide, 1800), 0.22)
    # done: three soft plucked notes, falling gently away
    out = [0.0] * int(1.6 * RATE)
    for k, f in enumerate((392.0, 493.88, 587.33)):
        start = int(k * 0.14 * RATE)
        period = int(RATE / f)
        rng = random.Random(10 + k)
        buf = lowpass([rng.uniform(-1, 1) for _ in range(period)], 2500)
        for i in range(int(1.3 * RATE)):
            j = i % period
            s = buf[j]
            buf[j] = 0.994 * 0.5 * (buf[j] + buf[(j + 1) % period])
            if start + i < len(out):
                out[start + i] += s * 0.5 * min(1.0, (len(out) - start - i) / (0.3 * RATE))
    write("done", lowpass(out, 2200), 0.30)


if __name__ == "__main__":
    main()
