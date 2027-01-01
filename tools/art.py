"""A sound's picture, art/OWNER/NAME.json, as the bytes engine/msart.h calls ms_art. Else the one art/figures.txt names: an instrument with a face
(art/figures/NAME.json: colours 10-15 and its frames) in a place (art/places.json: colours 0-9 and all the rest).

{"scene": "water" | "grow" | "spark" | "road" | "bars" | "pulse",
 "colours": 16 of "#rrggbb": 0-4 the sky from the top, 5-7 water or ground from far to near, 8 hills, 9 stems and glints, 10-14 the sound's own, 15 the lightest,
 "set": {setting: 0..255, ...}, "knobs": [{"by": "macro1".."macro4" | "delay" | "reverb" | "wheel", "set": setting, "amount": -255..255}, ...],
 "sprites": [{"name": ..., "frames": [["..a..", ...], ...]}, ...]}        a pixel is a colour in hex, . lets through what is behind

water: one sprite, which floats while a note sounds, or falls in (fall: 255). grow: the flowers (frames: bud, half open, open, open), then
the leaf, then what flies about (2 frames). spark: what the notes throw (its frames: its life), then the one in the middle (on a floor its frames turn, in the air they open with the sound, like a mouth).
road: what a note sends along it (frames: from far to near), then who drives (frames: 10 a second). bars (style 0: a meter, 64: houses,
128: pipes, 192: keys; joints: a bamboo's, or with keys a marimba): what flies up. pulse: what flies up, then the one in the middle, like
a mouth; its waves have colours 5-7, and come with the notes, or with what is heard (rate 0).
"""
import json
import struct
from itertools import groupby
from pathlib import Path

SCENES = {
    "water": "horizon sun_x sun_y sun_size stars swell glints hills fall rings drift".split(),
    "grow": "ground rise sway leaves height stars petals stay sun_x sun_y sun_size fliers".split(),
    "spark": "rate speed gravity spread drag life swirl from_y stars glow trail floor".split(),
    "road": "horizon speed sun_size slices stars hills lines lanes sway".split(),
    "bars": "style floor width height fall joints throw stars sun_x sun_y sun_size".split(),
    "pulse": "speed width rate y stars shake throw".split(),
}
BY = ["macro1", "macro2", "macro3", "macro4", "delay", "reverb", "wheel"]
PARAMS, KNOBS, SPRITES = 12, 6, 6
ART = Path(__file__).resolve().parent.parent / "art"
HEAD = 4 + PARAMS + 32 + 4 * KNOBS + 8 * SPRITES


def find(sound):
    """the picture of a sound, or None"""
    own = ART / f"{sound}.json"
    if own.is_file():
        return json.loads(own.read_text())
    for line in (ART / "figures.txt").read_text().split("\n"):
        if line.startswith(f"{sound} "):
            _, name, where = line.split()
            figure, place = json.loads((ART / f"figures/{name}.json").read_text()), json.loads((ART / "places.json").read_text())[where]
            return {**place, "colours": place["colours"] + figure["colours"], "sprites": place["sprites"] + [{"name": name, "frames": figure["frames"]}]}


def pack(doc, name):
    def no(what):
        raise SystemExit(f"art: {name}: {what}")

    names = SCENES.get(doc["scene"]) or no(f"scene {doc['scene']!r}")
    extra = (set(doc) - {"scene", "colours", "set", "knobs", "sprites"}) | (set(doc["set"]) - set(names))
    if extra:
        no(f"unknown: {', '.join(sorted(extra))}")
    sprites, knobs = doc.get("sprites", []), doc.get("knobs", [])
    if len(doc["colours"]) != 16 or len(sprites) > SPRITES or len(knobs) > KNOBS:
        no(f"16 colours, {SPRITES} sprites and {KNOBS} knobs at most")
    values = [doc["set"].get(n, 128 if n == "gravity" else 0) for n in names]
    if not all(0 <= v <= 255 for v in values):
        no("settings go from 0 to 255")
    rgb = [tuple(int(c[i:i + 2], 16) for i in (1, 3, 5)) for c in doc["colours"]]
    head = struct.pack("<4B", list(SCENES).index(doc["scene"]), len(sprites), len(knobs), 0) + bytes(values).ljust(PARAMS, b"\0")
    head += struct.pack("<16H", *((r >> 3) << 11 | (g >> 2) << 5 | b >> 3 for r, g, b in rgb))
    head += b"".join(struct.pack("<BBh", BY.index(k["by"]), names.index(k["set"]), k["amount"]) for k in knobs).ljust(4 * KNOBS, b"\0")
    table, data = b"", b""
    for s in sprites:
        w, h = len(s["frames"][0][0]), len(s["frames"][0])
        if any(len(f) != h or any(len(row) != w for row in f) for f in s["frames"]):
            no(f"sprite {s.get('name')}: its rows and frames differ in size")
        rows = [[0 if c == "." else int(c, 16) for c in row] for f in s["frames"] for row in f]
        plain = b"".join(bytes(a | b << 4 for a, b in zip(row[::2], (row + [0])[1::2])) for row in rows)
        runs = b"".join(bytes((min(n - k, 16) - 1) << 4 | c for k in range(0, n, 16)) for c, n in ((c, len(list(g))) for c, g in groupby(sum(rows, []))))
        table += struct.pack("<4BI", w, h, len(s["frames"]), len(runs) < len(plain), HEAD + len(data))
        data += min(plain, runs, key=len)
    out = head + table.ljust(8 * SPRITES, b"\0") + data
    return out + b"\0" * (-len(out) % 4)
