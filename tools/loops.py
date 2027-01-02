#!/usr/bin/env python3
"""The loops of the page, drums, bass and pads: what they have for a lead is a sound at the keys, without notes. tools/site.py takes them from here; the first comes with the firmware:

    python3 tools/loops.py > firmware/demo.h

A loop: id, name, 中文, style, tempo, swing (ticks, 96 a beat: a 1/16, or with "8" before it a 1/8, off the beat comes so much later), drums, bass, pad, lead, volume (%, SEQ's K4: 3 dB under the lead, and never over -20 LUFS), the four each a sound and
{setting: clicks} (engine/mstweak.h), then the notes:
  drums  a line a bar, used over and over; in it, for each key, 16 steps: 1 to 9 how hard, . nothing
  bass   a line a bar, NOTE:steps, - a rest, ~ after a note: into the next one (it slides, where the sound does)
  pad    a chord a bar, = the one before goes on, and the rhythm of it: [(step, steps)], none: as long as it lasts
"""
import struct
from pathlib import Path

TICK, STEPS = 24, 16                                  # ticks in a 1/16, steps in a bar
ATTACK, DECAY, SUSTAIN, RELEASE, CUTOFF, RESONANCE, DRIVE, LEVEL = range(8)
K, S, C, H, O, R = "36", "38", "39", "42", "46", "37"
NAMES = {n: i for i, n in enumerate("C C# D D# E F F# G G# A A# B".split())}
OWN = 255                                             # a macro, the delay, the reverb: as the sound has it

LOOPS = [
    ("night-drive", "NIGHT DRIVE", "夜行", "synthwave", 100, "0",
     ("drum/cloudbeer/808", {LEVEL: 14}, [{K: "9.......9.......", S: "....8.......8...", H: "5.4.6.4.5.4.6.4."}, {K: "9.......9.5.....", S: "....8.......8...", H: "5.4.6.4.5.4.6...", O: "..............5."},
                                 {K: "9.......9.......", S: "....8.......8...", H: "5.4.6.4.5.4.6.4."}, {K: "9.....7.9.......", S: "....8.......8.56", H: "5.4.6.4.5.4.6...", C: "....6.......6..."}]),
     ("cloudbeer/octave-bass", {LEVEL: -2}, [f"{n}1:2 {n}1:2 {n}2:2 {n}1:2 {n}1:2 {n}1:2 {n}2:2 {n}1:2" for n in "AAFFCCGG"]),
     ("cloudbeer/warm-pad", {ATTACK: -8, LEVEL: -8}, ["C4 E4", "=", "A3 C4", "=", "G3 E4", "=", "B3 D4", "="], []), "cloudbeer/glide-lead", 60),
    ("rainy-desk", "RAINY DESK", "雨天书桌", "lo-fi", 76, "7",
     ("kit/cloudbeer/acoustic-drums", {CUTOFF: -12, LEVEL: 9}, [{K: "8......5..7.....", S: "....7.......7...", H: "4.5.4.5.4.5.4.52"}, {K: "8......5..7..4..", S: "....7.......7...", H: "4.5.4.5.4.5.4.5."}]),
     ("cloudbeer/round-bass", {CUTOFF: -6, LEVEL: -11}, ["D2:6 -:1 D2:1 A1:4 C2:4", "G1:6 -:1 G1:1 D2:4 B1:4", "C2:6 -:1 C2:1 G1:4 B1:4", "A1:6 -:1 A1:1 E1:4 C#2:4"]),
     ("cloudbeer/soft-keys", {LEVEL: -8}, ["F3 C4", "F3 B3", "E3 B3", "G3 C#4"], [(0, 7), (7, 8)]), "strike/vcsl/vibraphone", 60),
    ("late-house", "LATE HOUSE", "深夜浩室", "house", 122, "3",
     ("drum/cloudbeer/909", {LEVEL: 25}, [{K: "9...9...9...9...", C: "....7.......7...", H: "3.33..33.33...33", O: "..6...6...6...6."}, {K: "9...9...9...9...", C: "....7.......7..4", H: "3.33..33.33...33", O: "..6...6...6...6."}]),
     ("cloudbeer/organ-bass", {LEVEL: 1}, ["A1:3 -:3 A1:2 -:2 C2:2 D2:2 E2:2", "A1:3 -:3 A1:2 -:2 G1:2 A1:2 C2:2", "D2:3 -:3 D2:2 -:2 F2:2 D2:2 C2:2", "E2:3 -:3 E2:2 -:2 D2:2 B1:2 G#1:2"]),
     ("cloudbeer/poly-keys", {LEVEL: -14}, ["G3 C4 E4", "G3 C4 E4", "A3 C4 F4", "G#3 B3 D4"], [(0, 2), (3, 2), (6, 1), (10, 3)]), "cloudbeer/pluck", 70),
    ("warehouse", "WAREHOUSE", "仓库", "techno", 132, "0",
     ("drum/cloudbeer/909", {}, [{K: "9...9...9...9...", H: "3.3.3.3.3.3.3.3.", O: "..6...6...6...6.", R: "...4..4....4..4."}, {K: "9...9...9...9...", H: "3.3.3.3.3.3.3.33", O: "..6...6...6...6.", R: "...4..4....4.44.", C: "............5..."}]),
     ("cloudbeer/rubber-bass", {LEVEL: -8}, ["-:2 F1:1 F1:1 -:2 F1:1 F1:1 -:2 F1:1 F1:1 -:2 F1:1 G#1:1", "-:2 F1:1 F1:1 -:2 F1:1 F1:1 -:2 F1:1 F1:1 -:2 C2:1 D#2:1"]),
     ("cloudbeer/dark-drone", {ATTACK: -6, CUTOFF: 12, LEVEL: -4}, ["F2 C3", "=", "=", "=", "F2 C#3", "=", "=", "="], []), "cloudbeer/acid-bass", 75),
    ("cold-block", "COLD BLOCK", "冷街区", "trap", 140, "0",
     ("drum/cloudbeer/808", {LEVEL: -4}, [{K: "9.........7.....", C: "........8.......", H: "6.5.6.5.6.5.6555"}, {K: "..7...8.........", C: "........8.......", H: "6.5.6.5.656.5.6."},
                                 {K: "9.........7..7..", C: "........8.......", H: "6.5.6.5.6.5.6.5."}, {K: "..7...8.........", C: "........8.....4.", H: "6.5.6555566.5...", O: "..............5."}]),
     ("cloudbeer/808-sub", {LEVEL: -12}, ["C#2:10 C#2:6", "-:2 C#2:4 C#2:8 -:2", "A1:10 A1:3 A1:3", "-:2 G#1:4 G#1:8 -:2"]),
     ("cloudbeer/bottle-choir", {LEVEL: -13}, ["G#3 E4", "=", "C#4 E4", "G#3 C4"], []), "cloudbeer/fm-bell", 75),
    ("back-steps", "BACK STEPS", "台阶", "boom bap", 90, "8",
     ("kit/cloudbeer/acoustic-drums", {LEVEL: 5}, [{K: "9..5......8.....", S: "....8..3.3..8...", H: "6.5.6.5.6.5.6.5."}, {K: "9..5...6..8.....", S: "....8..3....8..3", H: "6.5.6.5.6.5.6...", O: "..............5."}]),
     ("pluck/dsmolken/double-bass-pizz", {LEVEL: 15}, ["E2:3 -:3 E2:2 -:2 G2:2 A2:2 B2:2", "E2:3 -:3 D2:2 -:2 B1:4 D2:2", "C2:3 -:3 C2:2 -:2 E2:2 G2:4", "B1:3 -:3 B1:2 -:2 D#2:2 F#2:4"]),
     ("strike/jlearman/rhodes", {LEVEL: 1}, ["G3 D4", "=", "E3 B3", "D#3 A3"], [(0, 6), (10, 5)]), "blow/mtg/tenor-sax", 65),
    ("fast-water", "FAST WATER", "急流", "drum & bass", 172, "0",
     ("kit/cloudbeer/acoustic-drums", {LEVEL: 25}, [{K: "9.........8.....", S: "....8..3.3..8...", H: "6.4.6.4.6.4.6.4."}, {K: "9.........8.....", S: "....8..3.4....8.", H: "6.4.6.4.6.4.6.4."}]),
     ("cloudbeer/reese-bass", {LEVEL: -2}, ["D1:16~", "D1:10 F1:6", "A#1:16~", "A#1:10 C2:6", "D1:16~", "D1:10 F1:6", "G1:16~", "A1:10 C2:6"]),
     ("cloudbeer/warm-pad", {ATTACK: -6, CUTOFF: 4, LEVEL: -9}, ["D4 F4", "=", "D4 F4", "=", "A3 F4", "=", "A#3 D4", "C#4 E4"], []), "cloudbeer/supersaw", 60),
    ("island-noon", "ISLAND NOON", "海岛正午", "reggae", 74, "84",
     ("kit/cloudbeer/acoustic-drums", {LEVEL: 17}, [{K: "........9.......", R: "........7.......", H: "5.4.6.4.5.4.6.4."}, {K: "........9.......", R: "........7.....4.", H: "5.4.6.4.5.4.....", O: "............5..."}]),
     ("cloudbeer/round-bass", {LEVEL: -13}, ["-:2 A1:2 A1:2 C2:2 E2:4 -:4", "-:2 D2:2 D2:2 F2:2 A2:4 -:4", "-:2 A1:2 A1:2 C2:2 E2:4 -:4", "-:2 G1:2 G1:2 B1:2 D2:4 -:4"]),
     ("cloudbeer/clav-keys", {LEVEL: -16}, ["A3 C4 E4", "A3 D4 F4", "A3 C4 E4", "G3 B3 D4"], [(4, 1), (12, 1)]), "blow/fese/melodica", 100),
    ("blue-window", "BLUE WINDOW", "蓝窗", "bossa nova", 128, "0",
     ("kit/vcsl/hand-drums", {LEVEL: 25}, [{"70": "5.4.5.4.5.4.5.4.", "64": "7.....4.7.....4.", "62": "..4.....5..4....", "82": "....5.........5."}, {"70": "5.4.5.4.5.4.5.4.", "64": "7.....4.7.....4.", "62": "..4..4....4.....", "82": "....5.....5..5.."}]),
     ("pluck/dsmolken/double-bass-pizz", {LEVEL: 8}, ["D2:6 A2:2 A2:6 D2:2", "G2:6 D2:2 D2:6 G2:2", "C2:6 G2:2 G2:6 C2:2", "A2:6 E2:2 E2:6 A2:2"]),
     ("pluck/meta/nylon-guitar", {LEVEL: -12}, ["F3 C4", "F3 B3", "E3 B3", "G3 C#4"], [(0, 3), (4, 2), (7, 3), (12, 3)]), "blow/ixox/flute", 60),
    ("slow-dance", "SLOW DANCE", "慢舞", "soul", 66, "88",
     ("kit/cloudbeer/acoustic-drums", {LEVEL: 10}, [{K: "8.......7.5.....", S: "....7.......7...", "51": "5.4.5.4.5.4.5.4."}, {K: "8.......7.5.....", S: "....7.......7.3.", "51": "5.4.5.4.5.4.5.4."}]),
     ("cloudbeer/organ-bass", {LEVEL: -10}, ["C2:8 -:2 G1:2 B1:4", "A1:8 -:2 E1:2 G1:4", "F1:8 -:2 C2:2 F1:4", "G1:8 -:2 D2:2 B1:4"]),
     ("blow/vsco/organ-quiet", {LEVEL: -6}, ["G3 E4", "C4 E4", "A3 C4", "B3 F4"], []), "blow/mtg/alto-sax", 60),
    ("robot-market", "ROBOT MARKET", "机器人市场", "electro", 116, "0",
     ("drum/cloudbeer/808", {}, [{K: "9..7......8.....", S: "....8.......8...", H: "6.666.666.666.66", "56": "..4...4....4...."}, {K: "9..7..7...8.....", S: "....8.......8.5.", H: "6.666.666.666.66", "56": "..4...4....4..4."}]),
     ("cloudbeer/fm-bass", {LEVEL: -9}, ["G1:2 G1:1 -:1 G2:1 -:1 G1:2 A#1:2 -:2 G1:2 F1:2", "G1:2 G1:1 -:1 G2:1 -:1 G1:2 D2:2 -:2 C2:2 A#1:2", "D#1:2 D#1:1 -:1 D#2:1 -:1 D#1:2 G1:2 -:2 D#1:2 D#2:2", "F1:2 F1:1 -:1 F2:1 -:1 F1:2 A1:2 -:2 C2:2 F2:2"]),
     ("cloudbeer/pwm-pad", {ATTACK: -10, LEVEL: -7}, ["A#3 D4", "=", "G3 A#3", "A3 C4"], []), "cloudbeer/sync-lead", 75),
    ("pocket-quest", "POCKET QUEST", "口袋冒险", "chiptune", 150, "0",
     ("drum/cloudbeer/606", {LEVEL: -12}, [{K: "9.....7.9.......", S: "....8.......8...", H: "5.5.5.5.5.5.5.5."}, {K: "9.....7.9.....7.", S: "....8.......8.55", H: "5.5.5.5.5.5.5..."}]),
     ("cloudbeer/fm-bass", {LEVEL: -12}, [f"{a}:2 {b}:2 {a}:2 {b}:2 {a}:2 {b}:2 {a}:2 {b}:2" for a, b in (("C2", "G2"), ("G1", "D2"), ("A1", "E2"), ("F1", "C2"))]),
     ("cloudbeer/pwm-keys", {LEVEL: -13}, ["G3 C4 E4", "G3 B3 D4", "A3 C4 E4", "A3 C4 F4"], [(2, 1), (6, 1), (10, 1), (14, 1)]), "cloudbeer/chip-lead", 85),
    ("deep-field", "DEEP FIELD", "深空", "ambient", 70, "0",
     ("kit/sccollins/taiko", {}, [{"36": "7...............", "67": "..........3....."}, {"36": "......4.........", "69": "............3..."}]), None,
     ("cloudbeer/evolving-pad", {LEVEL: -10}, ["D3 A3 E4", "=", "A#2 F3 D4", "=", "C3 G3 E4", "=", "A2 E3 C#4", "="], []), "cloudbeer/golden-bell", 100),
    ("lantern-street", "LANTERN STREET", "灯笼街", "国风", 84, "0",
     ("kit/cloudbeer/jingju-luogu", {LEVEL: 4}, [{"36": "8.....5.7.......", "76": "..4.5...4.4.5...", "81": "6..............."}, {"36": "8.....5.7...5...", "76": "..4.5...4.4.5.4.", "55": "............4..."}]),
     ("cloudbeer/round-bass", {LEVEL: -11}, ["D2:8 A1:4 D2:4", "G1:8 D2:4 G1:4", "A1:8 E2:4 A1:4", "D2:8 C2:4 A1:4"]),
     ("cloudbeer/bottle-choir", {LEVEL: -14}, ["A3 D4", "B3 D4", "C4 E4", "A3 E4"], []), "blow/cloudbeer/bangdi", 70),
    ("river-steps", "RIVER STEPS", "河边台阶", "tabla", 92, "0",
     ("kit/mmiron/tabla", {LEVEL: 5}, [{"36": "8.....6.........", "48": "..7.7...7.7.7.7.", "53": ".4.4.4.4.4.4.4.4"}, {"36": "........8.....6.", "48": "7.7.7.7...7.7...", "53": ".4.4.4.4.4.4.444"}]), None,
     ("blow/cabledmess/harmonium", {LEVEL: -13}, ["D3 A3", "=", "=", "=", "C3 A3", "=", "D3 A3", "="], []), "pluck/raikar/sitar", 85),
    ("carnival", "CARNIVAL", "嘉年华", "samba", 104, "0",
     ("kit/freesound/samba", {LEVEL: 19}, [{"35": "5.......5.......", "36": "....8.......8...", "38": "6.346.346.346.34", "52": "..6.6..6.6.6..6."}, {"35": "5.......5.......", "36": "....8.......8.5.", "38": "6.346.346.346.34", "67": "6..6......6.....", "68": "......6.6....6.."}]),
     ("cloudbeer/round-bass", {LEVEL: -7}, ["G1:3 D2:1 G1:4 G1:3 D2:1 G2:4", "C2:3 G1:1 C2:4 C2:3 G1:1 E2:4", "A1:3 E2:1 A1:4 A1:3 E2:1 A1:4", "D2:3 A1:1 D2:4 D2:3 A1:1 F#1:4"]),
     ("cloudbeer/analog-brass", {LEVEL: -10}, ["B3 D4", "C4 E4", "C4 E4", "C4 F#4"], [(0, 2), (3, 2), (10, 2), (13, 2)]), "blow/vsco/trumpet", 45),
]


def fnv(text):
    h = 2166136261
    for b in text.encode():
        h = (h ^ b) * 16777619 & 0xFFFFFFFF
    return h


def key(name):
    return NAMES[name[:-1]] + 12 * (int(name[-1]) + 1)


def song(loop):
    """-> the ids of its sounds in their places, None for an empty one, and the bytes (engine/mssong.h)"""
    ident, _, _, _, tempo, swing, drums, bass, pad, lead, volume = loop
    unit, late = (2, int(swing[1:])) if len(swing) > 1 and swing[0] == "8" else (1, int(swing))
    bars = max(4, len(drums[2]), len(bass[2]) if bass else 0, len(pad[2]))
    notes = []

    def put(sound, step, length, note, velocity):
        begin, end = ((int(x) * TICK + (late if int(x) % (2 * unit) == unit else 0)) for x in (step, step + max(1, length)))
        notes.append((begin, max(6, end - begin - (TICK if length < 1 else 0) - (0 if sound == 1 and length == int(length) else 3)), note, velocity, sound, sound))

    for bar in range(bars):
        at = bar * STEPS
        for note, line in drums[2][bar % len(drums[2])].items():
            assert len(line) == STEPS, (ident, note, line)
            for i, c in enumerate(line):
                if c != ".":
                    put(0, at + i, 1, int(note), 10 + 13 * int(c))
        if bass:
            i = at
            for word in bass[2][bar % len(bass[2])].split():
                name, _, steps = word.partition(":")
                slides, steps = steps.endswith("~"), int(steps.rstrip("~"))
                if name != "-":
                    begin, length = i * TICK + (late if i % (2 * unit) == unit else 0), steps * TICK
                    notes.append((begin, length + 6 if slides else max(12, length * 7 // 8), key(name), 96 if i % 4 else 104, 1, 1))
                i += steps
            assert i == at + STEPS, (ident, bar, "bass")
        if pad[2][bar % len(pad[2])] != "=" or pad[3]:
            chord, long = pad[2][bar % len(pad[2])], 1
            back = bar
            while chord == "=":
                back -= 1
                chord = pad[2][back % len(pad[2])]
            while bar + long < bars and pad[2][(bar + long) % len(pad[2])] == "=":
                long += 1
            for step, steps in pad[3] or [(0, long * STEPS)]:
                for name in chord.split():
                    put(2, at + step, steps, key(name), 88)
    length = bars * STEPS * TICK
    notes = sorted({(at, min(long, length - at) if sound != 1 else min(long, length), *rest) for at, long, *rest in notes for sound in (rest[2],)})
    assert len(notes) <= 256, (ident, len(notes))
    data = struct.pack("<IHH4B", 0x31474E53, length, len(notes), tempo, (0 if late else 3) | (100 - volume) // 5 << 3, 2, 3)
    ids = []
    for part in (drums, bass, pad, (lead, {})):
        ids.append(part and part[0])
        by = part[1] if part else {}
        data += struct.pack("<I16b6B2x", fnv(part[0]) if part else 0, *(by.get(i, 0) for i in range(16)), *[OWN if part else 0] * 6)
    return ids, data + b"".join(struct.pack("<HH4B", *n) for n in notes)


if __name__ == "__main__":
    data = song(LOOPS[0])[1]
    print("/* by tools/loops.py: do not edit */\nstatic const _Alignas(4) uint8_t DEMO[] = {")
    for i in range(0, len(data), 32):
        print("    " + ", ".join(map(str, data[i:i + 32])) + ",")
    print("};")
