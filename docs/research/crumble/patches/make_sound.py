#!/usr/bin/env python3
"""Six seconds of made sound for the crumble strip: a slow swell with hits, quiet at the start, loud near the end."""
import math, random, struct, sys, wave

RATE = 48000
random.seed(7)
out = bytearray()
noise = 0.0
for n in range(RATE * 6):
    t = n / RATE
    swell = min(1.0, max(0.0, (t - 0.4) / 4.6)) ** 1.2
    if t > 5.3:
        swell *= max(0.0, 1.0 - (t - 5.3) / 0.7)
    beat = (t * 2.0) % 1.0
    kick = math.sin(2 * math.pi * 55 * t) * math.exp(-beat * 7.0)
    noise = random.uniform(-1, 1)
    hat = noise * math.exp(-((t * 4.0) % 1.0) * 14.0)
    pad = sum(math.sin(2 * math.pi * f * t) for f in (110.0, 164.8, 220.0)) / 3.0
    v = swell * (0.55 * pad + 0.35 * kick + 0.45 * hat)
    out += struct.pack("<h", int(max(-1.0, min(1.0, v)) * 30000))
with wave.open(sys.argv[1], "wb") as w:
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(RATE)
    w.writeframes(bytes(out))
