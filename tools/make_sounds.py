#!/usr/bin/env python3
# Hearthpuzzle - jigsaw puzzles from your own pictures in Skyrim Special Edition.
# Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).
"""Synthesises the table's sounds (mono 16-bit 44.1 kHz WAV) into assets/sounds:

  pick.wav   a piece lifted off the table: a soft card tick
  snap.wav   pieces pressed together: a short cardboard click with a little wooden knock under it
  done.wav   the puzzle finished: a few warm plucked notes
  open.wav   the box lid lifted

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


def env(n, attack, decay):
    return [min(1.0, i / max(1, attack * RATE)) * math.exp(-i / (decay * RATE)) for i in range(n)]


def main():
    # pick: a dry tick, high and short
    n = noise(0.05, 1)
    e = env(len(n), 0.0005, 0.008)
    write("pick", [a * b for a, b in zip(bandpass(n, 3200, 1.5), e)], 0.45)
    # snap: click + thunk
    n = noise(0.12, 2)
    click = [a * b for a, b in zip(bandpass(n, 2100, 2.5), env(len(n), 0.0003, 0.006))]
    thunk = [math.sin(2 * math.pi * 180 * i / RATE) * math.exp(-i / (0.025 * RATE)) * 0.6 for i in range(len(n))]
    write("snap", [a + b for a, b in zip(click, thunk)], 0.7)
    # open: a cardboard lid sliding off, then a soft tap
    n = noise(0.35, 3)
    slide = [a * b for a, b in zip(bandpass(n, 900, 0.8), [math.sin(math.pi * min(1, i / (0.3 * RATE))) * 0.5 for i in range(len(n))])]
    tap = [0.0] * int(0.28 * RATE) + [math.sin(2 * math.pi * 210 * i / RATE) * math.exp(-i / (0.03 * RATE)) for i in range(int(0.07 * RATE))]
    write("open", [a + b for a, b in zip(slide, tap + [0.0] * (len(slide) - len(tap)))], 0.5)
    # done: plucked notes (a little Karplus-Strong), a rising major arpeggio
    out = [0.0] * int(2.2 * RATE)
    for k, f in enumerate((392.0, 493.88, 587.33, 783.99)):
        start = int(k * 0.16 * RATE)
        period = int(RATE / f)
        rng = random.Random(10 + k)
        buf = [rng.uniform(-1, 1) for _ in range(period)]
        for i in range(int(1.6 * RATE)):
            j = i % period
            s = buf[j]
            buf[j] = 0.996 * 0.5 * (buf[j] + buf[(j + 1) % period])
            if start + i < len(out):
                out[start + i] += s * 0.5
    write("done", out, 0.6)


if __name__ == "__main__":
    main()
