#!/usr/bin/env python3
"""The loop an FM-1 has in place 1 until another is kept there: python3 tools/demo.py > firmware/demo.h (and bank/demo.song, the same for a computer to send)."""
import struct
from pathlib import Path

STEP, BAR, BARS, TEMPO, GRID = 24, 16, 8, 110, 3      # ticks in a 1/16, steps in a bar; GRID: 1/16
DRUMS, BASS, PAD, LEAD = range(4)                     # the sounds, and the layers: REC held takes the lead away first
KICK, SNARE, CLAP, HAT, OPEN, LOW, MID = 36, 38, 39, 42, 46, 45, 47
#          id, {setting: clicks} (engine/mstweak.h), macros (all it has: none is 0) in %, delay and reverb in %
SOUNDS = [("drum/cloudbeer/808", {}, [50, 50, 50, 0], 0, 0), ("cloudbeer/restless-bass", {7: -11}, [55, 40], 0, 0),
          ("cloudbeer/dark-drone", {0: -16, 3: -12, 7: 8}, [90], 0, 30), ("cloudbeer/chip-lead", {7: -6}, [30], 0, 0)]
NAMES = {n: i for i, n in enumerate("C C# D D# E F F# G G# A A# B".split())}
notes = []


def put(sound, step, length, key, velocity):
    notes.append((step * STEP, max(1, int(length * STEP)), key, velocity, sound, sound))


def line(sound, bar, text, velocity, gate):           # "A4:3 -:2": a note and its steps, - a rest
    at = bar * BAR
    for word in text.split():
        name, _, steps = word.partition(":")
        steps = int(steps or 1)
        if name != "-":
            put(sound, at, steps * gate, NAMES[name[:-1]] + 12 * (int(name[-1]) + 1), velocity + (8 if at % 4 == 0 else 0))
        at += steps
    assert at == (bar + 1) * BAR, (bar, text)


for bar in range(BARS):
    at, last = bar * BAR, bar == BARS - 1
    for s in (0, 6, 10) if bar % 2 == 0 else (0, 3, 10):
        put(DRUMS, at + s, 1, KICK, 112 if s == 0 else 92)
    for s in (4,) if last else (4, 12):
        put(DRUMS, at + s, 1, SNARE, 100)
    for s in range(0, 12 if last else 16, 2):
        put(DRUMS, at + s, 1, OPEN if s == 14 and bar % 2 else HAT, 84 if s % 4 == 2 else 60)
    if bar % 4 == 3:
        put(DRUMS, at + 4, 1, CLAP, 90)
for s, key in ((12, SNARE), (13, MID), (14, MID), (15, LOW)):
    put(DRUMS, 7 * BAR + s, 1, key, 84 + 6 * (s - 12))

for bar, (root, up) in enumerate([("A1", "G1"), ("A1", "E1"), ("F1", "A1"), ("G1", "B1"), ("A1", "G1"), ("A1", "C2"), ("D2", "A1"), ("E1", "G#1")]):
    high = root[:-1] + str(int(root[-1]) + 1)
    line(BASS, bar, f"{root}:3 {root}:3 {high}:2 -:2 {root}:2 {high}:2 {up}:2", 96, .8)

for bar, bars, keys in ((0, 2, (57, 60)), (2, 1, (53, 60)), (3, 1, (55, 62)), (4, 2, (57, 64)), (6, 1, (57, 62)), (7, 1, (56, 59))):
    for key in keys:
        put(PAD, bar * BAR, bars * BAR - 1, key, 88)

for bar, text in enumerate(("A4:3 C5:3 E5:2 D5:2 C5:2 D5:2 B4:2", "A4:3 G4:3 A4:6 -:2 E4 G4", "A4:3 C5:3 F5:2 E5:2 C5:2 A4:4", "G4:3 B4:3 D5:6 -:2 E5 D5",
                            "A4:3 C5:3 E5:2 G5:2 E5:2 D5:2 C5:2", "D5:3 C5:3 A4:6 -:4", "D5 F5 A5 F5 " * 4, "E5 G#5 B5 G#5 E5 G#5 B5 G#5 E5:2 D5:2 B4:2 G#4:2")):
    line(LEAD, bar, text, 88, .8)


def fnv(text):
    h = 2166136261
    for b in text.encode():
        h = (h ^ b) * 16777619 & 0xFFFFFFFF
    return h


assert len(notes) <= 256, len(notes)
data = struct.pack("<IHH4B", 0x31474E53, BARS * BAR * STEP, len(notes), TEMPO, GRID, PAD, LEAD)
for ident, by, macros, delay, reverb in SOUNDS:
    data += struct.pack("<I16b6B", fnv(ident), *(by.get(i, 0) for i in range(16)), *(macros + [0] * 4)[:4], delay, reverb) + bytes(2)
data += b"".join(struct.pack("<HH4B", at, length, key, velocity, layer, sound) for at, length, key, velocity, layer, sound in sorted(notes))
(Path(__file__).resolve().parent.parent / "bank/demo.song").write_bytes(data)
print("/* by tools/demo.py: do not edit */\nstatic const _Alignas(4) uint8_t DEMO[] = {")
for i in range(0, len(data), 32):
    print("    " + ", ".join(map(str, data[i:i + 32])) + ",")
print("};")
