#!/usr/bin/env python3
"""Writes a short, soft two-note chime as 16-bit PCM WAV for the Home Menu banner (bannertool -a)."""
import math
import struct
import sys
import wave

# usage: make_chime.py out.wav [rate] [channels]   (Home Menu banners: 32728 Hz mono works well)
out = sys.argv[1] if len(sys.argv) > 1 else "chime.wav"
RATE = int(sys.argv[2]) if len(sys.argv) > 2 else 44100
CHANNELS = int(sys.argv[3]) if len(sys.argv) > 3 else 2


def tone(freq, start, length, total):
    for i in range(int(length * RATE)):
        t = i / RATE
        env = min(1.0, t / 0.01) * math.exp(-t * 6.0)  # quick attack, gentle decay
        s = math.sin(2 * math.pi * freq * t) + 0.3 * math.sin(4 * math.pi * freq * t)
        total[int(start * RATE) + i] += 0.25 * env * s


samples = [0.0] * int(1.2 * RATE)
tone(659.25, 0.00, 0.9, samples)  # E5
tone(987.77, 0.18, 1.0, samples)  # B5

with wave.open(out, "wb") as w:
    w.setnchannels(CHANNELS)
    w.setsampwidth(2)
    w.setframerate(RATE)
    frames = bytearray()
    for s in samples:
        v = int(max(-1.0, min(1.0, s)) * 32767)
        frames += struct.pack("<h", v) * CHANNELS
    w.writeframes(bytes(frames))
print("wrote", out)
