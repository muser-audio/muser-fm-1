#!/usr/bin/env -S uv run
# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy"]
# ///
"""Turn muser synth sounds into C tables for engine/msynth.c: PATCHES[], in the order given, and TABLES[], the wavetables
they share.

    uv run tools/yinse2c.py YINSE_ROOT cloudbeer/restless-bass ... > patch.h      (or the path of a .yinse.json)
    uv run tools/yinse2c.py YINSE_ROOT --tables cloudbeer/basic ... > firmware/tables.h      only wavetables

owner/name=4 allows that sound 4 voices at most (for one too heavy for 6: tests/load.py); VOICES=3 in the environment does so for all. Anything the engine does not play is an error, never left out quietly.
"""
import json
import math
import os
import re
import struct
import sys
import wave
import zlib
from pathlib import Path

import numpy as np

import art
import held
import kit

MAX = dict(osc=4, unison=7, lfo=6, macros=4, voices=6)
TOP = 511           # harmonics kept in the brightest rung (muser: 1023); 8 samples a period, 4 in the two brightest rungs
FILTERS = ["off", "lp12", "lp24", "hp12", "hp24", "bp12", "notch"]
FX_RAM, CHORUS_LEN, TEMPO = 57344, 2048, 120        # engine/msfx.h (that has room for one more chorus: mstweak.c); beats are turned into seconds here
SHAPES = ["sine", "triangle", "saw_up", "saw_down", "square", "chaos", "drawn", "wander"]
SINGERS, VOICES = 4, 16      # engine/msynth.h: MS_LAYER, MS_VOICES
WARPS = ["", "sync", "squeeze"]
INFO = {"format", "version", "name", "zh", "description", "kind", "source", "license"}
M64 = (1 << 64) - 1


def die(what):
    sys.exit(f"yinse2c: {what}")


def take(where, given, **known):
    """the fields of one object with muser's defaults; a field not in `known` stops the conversion"""
    extra = set(given) - set(known)
    if extra:
        die(f"{where}: not supported by the FM-1 engine: {', '.join(sorted(extra))}")
    return {**known, **given}


def only(where, d, **allowed):
    for k, v in allowed.items():
        if d.pop(k) != v:
            die(f"{where}.{k}: only {v!r} is supported")


# --- wavetables ---
def ladder(top):
    out, step = [top], 1
    while out[-1] > 1:
        n = max(1, int(top * 0.5 ** (step / 2)))
        if n < out[-1]:
            out.append(n)
        step += 1
    return out


def read_table(root, spec):
    m = re.fullmatch(r"yinse:wavetable/([\w-]+)/([\w-]+)", spec) if isinstance(spec, str) else None
    if not m:
        die(f"wavetable {spec!r}: only yinse:wavetable/<owner>/<name>")
    folder = root / "wavetables" / m[1] / m[2]
    size = json.loads((folder / "meta.json").read_text())["frame"]
    with wave.open(str(folder / f"{m[2]}.wav")) as w:
        if (w.getsampwidth(), w.getnchannels()) != (2, 1):
            die(f"{spec}: a 16-bit mono wav is needed")
        x = np.frombuffer(w.readframes(w.getnframes()), "<i2") / 32768.0
    x = x[: len(x) // size * size].reshape(-1, size)
    if not 1 <= len(x) <= 255:
        die(f"{spec}: {len(x)} frames")
    return x * 0.5 / np.sqrt((x ** 2).mean(1)).max()     # as muser: the loudest frame at an RMS of 0.5


def table_c(name, frames):
    size = frames.shape[1]
    spectrum = np.fft.rfft(frames, axis=1)
    levels = []
    for h in ladder(min(TOP, (size - 1) // 2)):
        n = min(2048, max(512, 1 << math.ceil(math.log2(8 * h))))
        bins = np.zeros((len(frames), n // 2 + 1), complex)
        bins[:, : h + 1] = spectrum[:, : h + 1] / np.sinc(np.arange(h + 1) / n) ** 2     # what reading between samples takes away
        y = np.fft.irfft(bins, n, axis=1) * n / size
        levels.append((h, n, np.concatenate([y, y[:, :1]], axis=1)))
    peak = max(abs(y).max() for _, _, y in levels)
    out, total = [], 0
    for i, (_, _, y) in enumerate(levels):
        q = np.round(y / peak * 32767).astype(int).ravel()
        total += 2 * len(q)
        rows = [",".join(map(str, q[k: k + 24])) for k in range(0, len(q), 24)]
        out.append(f"static const int16_t {name}_{i}[] = {{\n" + ",\n".join(rows) + "};")
    out.append(f"static const ms_level {name}_levels[] = {{" +
               ", ".join(f"{{{h}, {n.bit_length() - 1}, {name}_{i}}}" for i, (h, n, _) in enumerate(levels)) + "};")
    out.append(f"static const ms_table {name} = {{{len(frames)}, {len(levels)}, {f32(peak / 32767)}, {name}_levels}};")
    print(f"{name}: {len(frames)} frames, {len(levels)} levels, {total / 1024:.0f} KB", file=sys.stderr)
    return "\n".join(out)


# --- partials (engine/msmodal.h) ---
def between(takes, velocity):
    """what muser plays at a velocity from these recordings of one pitch (modal.rs, voice): the two around it mixed, or the nearest in proportion"""
    low = [t for t in takes if t["velocity"] < velocity]
    high = [t for t in takes if t["velocity"] >= velocity]
    if not low or not high:
        near = high[0] if high else low[-1]
        mix = [(near, 1.0, velocity / max(near["velocity"], 0.05))]
    else:
        x = (velocity - low[-1]["velocity"]) / (high[0]["velocity"] - low[-1]["velocity"])
        mix = [m for m in ((low[-1], 1 - x, 1.0), (high[0], x, 1.0)) if m[1] > 0]
    mix.sort(key=lambda m: -m[1])
    rows = []                                          # [harmonic number, ratio, {which recording: partial}]
    for i, (t, _, _) in enumerate(mix):
        for q in t["partials"]:
            n = q.get("n", 0)
            same = [r for r in rows if i not in r[2] and (r[0] == n if n else not r[0] and abs(r[1] - q["ratio"]) <= max(0.03, min(0.45, 0.02 * q["ratio"])))]
            if same:
                min(same, key=lambda r: abs(r[1] - q["ratio"]))[2][i] = q
            else:
                rows.append([n, q["ratio"], {i: q}])

    def blend(found, loud, times):
        total = sum(mix[i][1] for i in found)
        first = found[min(found)]
        out = {k: sum(mix[i][1] * q.get(k, 0) for i, q in found.items()) / total for k, v in first.items() if isinstance(v, (int, float))}
        out.update({k: sum(mix[i][1] * mix[i][2] * q.get(k, 0) for i, q in found.items()) for k in loud})
        for k in times:
            have = {i: q[k] for i, q in found.items() if q.get(k, 0) > 0}
            out[k] = math.exp(sum(mix[i][1] * math.log(t) for i, t in have.items()) / sum(mix[i][1] for i in have)) if have else 0.0
        return out

    partials = [{**blend(found, ("amp", "fast_amp"), ("t60", "fast_t60")), "n": n, "start": found[min(found)].get("start", 0)} for n, _, found in rows]
    bands = []
    for k in range(10):
        found = {i: b for i, (t, _, _) in enumerate(mix) for b in t.get("bands", []) if abs(b["hz"] / (31.25 * 2 ** k) - 1) < 0.02}
        if found:
            bands.append(blend(found, ("amp", "tail"), ("t60", "tail_t60")))
    return {**mix[0][0], "velocity": velocity, "partials": partials, "bands": bands}


def modal_c(name, doc, most=40):                    # engine/msmodal.h: MS_PARTIALS
    """muser's measured instrument: the loudest recording of each pitch has the list of partials, the softer ones their levels for it"""
    notes = [n for n in doc["notes"] if not n.get("articulation")]
    layers = sorted({n["velocity"] for n in notes})
    pitches = sorted({n["pitch"] for n in notes})
    if not notes or any(p != round(p) for p in pitches) or any(n.get("noise") for n in notes):
        die(f"{name}: only articulations, pitches between the keys or the old noise: not in the FM-1 engine")
    note = {(n["pitch"], n["velocity"]): n for n in notes}
    if doc.get("fixed_velocity"):                      # the same at both ends: any mix of them is it
        note = {(p, v): note[p, max(l for l in layers if (p, l) in note)] for p in pitches for v in (1 / 127, 1.0)}
        layers = [1 / 127, 1.0]
    elif len(layers) > 3 or len(note) != len(layers) * len(pitches):         # the engine has 3, the same for every pitch
        if len(layers) > 3:
            layers = [layers[0], layers[len(layers) // 2], layers[-1]]
        note = {(p, v): between(sorted((n for n in notes if n["pitch"] == p), key=lambda n: n["velocity"]), v) for p in pitches for v in layers}
    level = lambda a: 0 if a < 10 ** (-127 / 20) else max(1, min(255, round(255 + 40 * math.log10(a))))
    fade = lambda t: 255 if t >= held.STAYS / 2 else max(0, min(254, round(24 * math.log2(max(t, 0.02) / 0.02))))          # 255: it stays
    heads, body, at = b"", b"", 8 + 8 * len(pitches)
    for pitch in pitches:
        f0, rows = 440 * 2 ** ((pitch - 69) / 12), []
        takes = [note[pitch, v] for v in layers]
        for k in reversed(range(len(layers))):         # the loudest first: its partials, then what only softer ones have
            for q in takes[k]["partials"]:
                near = [r for r in rows if not r[k] and (r[3].get("n") == q["n"] if q.get("n") else not r[3].get("n") and abs(r[3]["ratio"] - q["ratio"]) <= max(0.03, min(0.45, 0.02 * q["ratio"])))]
                if near:
                    min(near, key=lambda r: abs(r[3]["ratio"] - q["ratio"]))[k] = q
                elif 16 < f0 * q["ratio"] < 19000:
                    rows.append([q if i == k else None for i in range(3)] + [q])

        def heard(q):                                  # roughly: lows and the very top are heard less
            hz = f0 * q["ratio"]
            return (hz * hz / (hz * hz + 150 ** 2) / (1 + (hz / 9000) ** 4)) ** 2 * (q["amp"] ** 2 * min(q["t60"], 30) + q["fast_amp"] ** 2 * max(q["fast_t60"], 0.02))

        whole = [sum(heard(r[k]) for r in rows if r[k]) or 1.0 for k in range(len(layers))]
        rows.sort(key=lambda r: -max(heard(r[k]) / whole[k] for k in range(len(layers)) if r[k]))
        rows = sorted(((r[3], r[:len(layers)]) for r in rows[:most]), key=lambda r: r[0]["ratio"])
        bands = []
        for k in range(10):
            b = [next((b for b in t["bands"] if abs(b["hz"] / (31.25 * 2 ** k) - 1) < 0.02), None) for t in takes]
            have = [x for x in b if x]
            if have:
                power = lambda x: math.sqrt((x["left"] ** 2 + x["right"] ** 2) / 2)
                geo = lambda key, of: math.exp(sum(math.log(x[key]) for x in of) / len(of)) if of else 0.02
                bands.append(bytes([k, *(level(x["amp"] * power(x)) if x else 0 for x in b), *[0] * (3 - len(b)),
                                    *(level(x.get("tail", 0) * power(x)) if x else 0 for x in b), *[0] * (3 - len(b)),
                                    fade(geo("t60", have)), fade(geo("tail_t60", [x for x in have if x.get("tail")])), 0]))
        hard = takes[-1]                               # a drum: how far it falls, how fast, and which others it stops
        heads += struct.pack("<BBBbHBB", round(pitch), len(rows), len(bands), max(-127, min(127, round(4 * hard.get("drop", 0)))), (at + len(body)) // 2, fade(hard.get("drop_t60", 0.02)), hard.get("group", 0))
        for q, same in rows:
            pad = [0] * (3 - len(same))
            body += struct.pack("<h10BbB", round(2400 * math.log2(q["ratio"])), *(level(x["amp"]) if x else 0 for x in same), *pad,
                                *(level(x["fast_amp"]) if x else 0 for x in same), *pad, fade(q["t60"]), fade(min(q["fast_t60"], q["t60"])),
                                min(255, round(510 * min(q["beat"], 0.45))), min(255, round(10 * abs(q["beat_cents"]))),
                                max(-127, min(127, round(127 * (q["left"] - q["right"]) / (q["left"] + q["right"])))), round(256 * q.get("start", 0) / math.tau) % 256)
        body += b"".join(bands)
    data = struct.pack("<HH4B", len(pitches), len(layers), *(max(1, round(127 * v)) for v in layers), *[0] * (3 - len(layers)), bool(doc.get("held"))) + heads + body
    data += bytes(-len(data) % 4)
    if len(data) > 131070:
        die(f"{name}: {len(data)} bytes of partials")
    words = [str(x) + "u" for x in struct.unpack(f"<{len(data) // 4}I", data)]
    print(f"{name}: {len(pitches)} pitches, {len(data) / 1024:.0f} KB of partials", file=sys.stderr)
    return "\n".join([f"static const uint32_t {name}_data[] = {{", ",\n".join(",".join(words[k: k + 16]) for k in range(0, len(words), 16)) + "};",
                      f"static const ms_table {name} = {{0, 0, {len(data)}.0f, 0, {name}_data}};"])


def modal_sound(name, doc):
    if doc["format"] == "muser-yinse-held":
        return {"zh": doc.get("zh", ""), "osc": [{"table": "partials", "level": 1.0, "random_phase": 0.0}], "tables": {"partials": {"modal": name}},
                "velocity": 0.0, "level_db": doc.get("level_db", 0.0) + 3.1, **held.sound(doc)}
    """such an instrument as a sound: one oscillator that is its partials, and the macros modal_start() and voice_render() know"""
    take(name, {k: v for k, v in doc.items() if k not in INFO}, notes=[], resonance=0.0, gestures={}, release=None, level_db=0.0, fixed_velocity=False)
    return {"zh": doc.get("zh", ""), "osc": [{"table": "partials", "level": 1.0, "random_phase": 0.0}], "tables": {"partials": {"modal": name}},
            "env": {"amp": {"attack": 0.001, "sustain": 1.0, "release": doc.get("release") or 30.0, "curve": 6.9078}}, "velocity": 0.0,
            "macros": [{"name": "tone", "value": 0.5}, {"name": "length", "value": 0.5}, {"name": "hammer", "value": 0.5}, {"name": "ring", "value": 0.0}],
            "voice": {"polyphony": 6}, "level_db": doc.get("level_db", 0.0) + 3.1}        # 6 dB below the recording: room for chords


# --- the chaotic LFO: the same path as muser's drift.rs, entered at the same point ---
def chaos_start(lfo):
    def step(q, h):
        x, y, z = q
        x1, y1 = x + h * 10 * (y - x), y + h * (x * (28 - z) - y)
        return x1, y1, z + h * (x1 * y1 - 8 / 3 * z)

    rng = (int(0.5 * 1e15) + 1) * 0x9E3779B97F4A7C15 & M64 | 1

    def dice():
        nonlocal rng
        rng ^= rng << 13 & M64
        rng ^= rng >> 7
        rng ^= rng << 17 & M64
        return (rng >> 11) / 2 ** 53

    for _ in range(4 + 2):      # four turns, then where the walk starts and where it goes first
        dice()
    a, b = dice(), dice()
    q = (2 * a - 1, 1.2, 15 + 10 * b)
    for _ in range(1500):
        q = step(q, 0.01)
    x = lfo ^ 0x9E3779B97F4A7C15
    x = (x ^ x >> 30) * 0xBF58476D1CE4E5B9 & M64
    x = (x ^ x >> 27) * 0x94D049BB133111EB & M64
    at = 1000 * ((x ^ x >> 31) >> 11) / 2 ** 53 * 64
    for _ in range(int(at) + 1):
        q = step(q, 0.75 / 64)
    return *q, at % 1


# --- C ---
def f32(x):
    s = f"{float(x):.9g}"
    return s + ("f" if "." in s or "e" in s else ".0f")


def braces(*items):
    return "{" + ", ".join(i if isinstance(i, str) else str(int(i)) if isinstance(i, (bool, int)) else f32(i) for i in items) + "}"


def seats(u, pan):
    """each unison voice's place and its two gains, as muser's start() and control() set them"""
    n, rows = u["voices"], []
    for i in range(n):
        x = 0.0 if n == 1 else 2 * i / (n - 1) - 1
        if n == 1:
            g = 1.0
        elif n == 2:
            g = math.sqrt(0.5)
        elif abs(x) < 1 / (n - 1) + 1e-9:
            g = math.sqrt(1 - u["blend"]) / (1 if n % 2 else math.sqrt(2))
        else:
            g = math.sqrt(u["blend"] / (n - (1 if n % 2 else 2)))
        at = max(-1.0, min(1.0, x * u["spread"]))
        side = [g * 2 * math.sin((1 + s * at) * math.pi / 4) * math.sin((1 + s * pan) * math.pi / 4) for s in (-1, 1)]
        rows.append((math.copysign(abs(x) ** 1.3, x), *side))
    return rows


def effects(chain, aux, send):
    """the sound's own effects, then a delay and a reverb at 0 if it has none: the knobs for them always do something"""
    out, ram = [], 0
    if aux:
        if len(aux) > 1 or aux[0]["type"] != "reverb" or aux[0].get("mix", 0.25) != 1.0:
            die("aux: only one reverb, with mix 1")
        if any(e["type"] == "reverb" for e in chain):
            die("aux: a reverb of its own as well")
        chain = chain + [{**aux[0], "mix": send, "send": True}]
    own = {e.get("type") for e in chain}
    spare = [{"type": "delay", "time_beats": 0.75, "feedback": 0.35, "mix": 0.0, "tone_hz": 3500, "ping_pong": 1.0},
             {"type": "reverb", "mix": 0.0, "decay_seconds": 2.6, "size": 0.75, "damping": 0.5}]
    chain = chain + [e for e in spare if e["type"] not in own]
    if len(chain) > 4:
        die(f"effects: {len(chain)} with the delay and the reverb, the FM-1 engine has 4")
    for i, e in enumerate(chain):
        at, kind = f"effects[{i}]", e.get("type")
        f = dict.fromkeys(("time", "feedback", "tone", "ping_pong", "decay", "damping", "size", "rate", "depth", "centre", "spread"), 0.0)
        voices, side = 1, e.get("send", False)
        e = {k: v for k, v in e.items() if k != "send"}
        if kind == "delay":
            e = take(at, e, type="", time_seconds=0.3, feedback=0.35, mix=0.3, time_beats=0.0, tone_hz=20000.0, ping_pong=0.0)
            f.update(time=e["time_beats"] * 60 / TEMPO or e["time_seconds"], feedback=e["feedback"], tone=e["tone_hz"], ping_pong=e["ping_pong"])
            ram += 2 * (int(f["time"] * 44100) + 1)
        elif kind == "reverb":
            e = take(at, e, type="", mix=0.25, decay_seconds=1.6, damping=0.5, size=0.5)
            f.update(decay=e["decay_seconds"], damping=e["damping"], size=e["size"])
            ram += math.ceil((13468 * (0.4 + 1.2 * e["size"]) + 684) * 44100 / 48000) + 12
        elif kind == "chorus":
            e = take(at, e, type="", rate_hz=0.8, depth_ms=3.0, mix=0.4, voices=3, delay_ms=15.0, spread=1.0, feedback=0.0)
            only(at, e, feedback=0.0)
            voices = max(1, min(8, round(e["voices"])))
            f.update(rate=e["rate_hz"], depth=e["depth_ms"] * 44.1, centre=e["delay_ms"] * 44.1, spread=e["spread"] / (1 << (voices - 1).bit_length()))
            if f["depth"] + f["centre"] > CHORUS_LEN - 70:
                die(f"{at}: the FM-1 engine's chorus reaches {(CHORUS_LEN - 70) / 44.1:.0f} ms back")
            ram += 2 * CHORUS_LEN
        else:
            die(f"{at}: {kind}, the FM-1 engine has delay, reverb and chorus")
        out.append(braces(f"MS_X_{kind.upper()}", voices, side, float(e["mix"]), *map(float, f.values())))
    if ram > FX_RAM:
        die(f"effects: {ram * 4 // 1024} KB of delay lines, the FM-1 engine has {FX_RAM * 4 // 1024}")
    return out


def convert(root, sound, tables):
    """(C code before the patch, the patch itself); tables: wavetable -> (C name, C code), filled in here"""
    sound, _, most = sound.partition("=")
    sound, _, more = sound.partition("@")
    most = int(most or MAX["voices"])
    if not 1 <= most <= MAX["voices"]:
        die(f"{sound}={most}: 1 to {MAX['voices']} voices")
    file = Path(sound)
    if re.fullmatch(r"[\w-]+(/[\w-]+){1,2}", sound):
        folder = root / "instruments/synth" / sound
        file = (folder if folder.is_dir() else root / "instruments" / sound) / f"{file.name}.yinse.json"
    elif not sound.endswith(".yinse.json"):
        die(f"{sound!r}: write it as owner/name (a synth), family/name or family/owner/name, or the path of a .yinse.json")
    name = file.name.removesuffix(".yinse.json")
    doc, measured, pieces = json.loads(file.read_text()), None, []
    if doc.get("format") in ("muser-yinse-modal", "muser-yinse-held"):
        measured = held.table(doc) if doc["format"] == "muser-yinse-held" else doc
    elif doc.get("format") in ("muser-yinse-kit", "muser-yinse-drum"):
        pieces = [p.get("keys") or [p["key"]] for p in doc["pieces"]]
        measured = kit.table(file, root)
        doc = {"format": "muser-yinse-modal", "zh": doc.get("zh", ""), **measured}
    if measured:
        doc = modal_sound(name, {**doc, "level_db": doc.get("level_db", 0.0) + float(more or 0)})
        if pieces:
            doc["range"] = kit.keys(pieces)
    elif more:
        die(f"{sound}@{more}: a level of its own is for measured instruments")
    aux, send = doc.pop("aux", None) or [], 0.0
    if len(doc.get("layers", [])) > 1:
        return choir(root, sound, most, name, doc, aux, tables)
    return patch(root, sound, most, name, doc, aux, send, tables, measured)


def choir(root, sound, most, name, doc, aux, tables):
    """several layers: singers who sing every note together, each a patch of its own (ms_throat)"""
    layers = doc.pop("layers")
    if any("osc" not in x for x in layers):
        die(f"{name}: layers that are other instruments")
    if len(layers) > SINGERS or sum(len(x["osc"]) for x in layers) > MAX["osc"]:
        die(f"{name}: {len(layers)} layers, {sum(len(x['osc']) for x in layers)} oscillators in all: the FM-1 engine has {SINGERS} and {MAX['osc']}")
    for k in ("macros", "voice", "send"):
        if any(x.get(k) != layers[0].get(k) for x in layers):
            die(f"{name}: the layers differ in {k}")
    made = [patch(root, sound, min(most, VOICES // len(layers)), name, {**doc, "layers": [x]}, aux, 0.0, tables, None, (i, len(layers))) for i, x in enumerate(layers)]
    more = f"y_{re.sub(r'\W', '_', name)}_more"
    return ("\n".join([before for before, _ in made] + [f"static const ms_patch {more}[] = {{\n" + ",\n".join(body for _, body in made[1:]) + "};"]),
            made[0][1].replace(".more = 0", f".more = {more}"))


def throat(name, doc, layers, gain):
    """the filters after the notes, the envelopes past the third, where the singer stands; takes them out of doc -> C, or None when there is nothing of it"""
    eqs = []
    while doc.get("effects") and doc["effects"][0].get("type") == "eq":
        e = take(f"{name}: eq", doc["effects"][0], type="", shape="lowpass", frequency=1000.0, q=0.707, gain_db=0.0)
        doc["effects"] = doc["effects"][1:]
        if e["shape"] not in ("lowpass", "highpass", "peak"):
            die(f"{name}: eq {e['shape']}: the FM-1 engine has lowpass, highpass and peak")
        eqs.append({"shape": e["shape"], "frequency": [e["frequency"]] + [0.0] * 4, "q": [e["q"]] + [0.0] * 4, "gain_db": [e["gain_db"]] + [0.0] * 4})
    names, rest, envs = [m["name"] for m in doc.get("macros", [])], [], dict(doc.get("env", {}))
    for m in doc.get("mod", []):
        if not (hit := re.fullmatch(r"effects(\d+)\.(\w+)", m["target"])):
            rest.append(m)
            continue
        at = int(hit[1]) - 1
        if at >= len(eqs) or hit[2] not in eqs[at] or hit[2] == "shape" or m["source"] not in names or m.get("via") or m.get("curve"):
            die(f"{name}: mod {m['source']} > {m['target']}: only a macro, and an eq that comes first")
        eqs[at][hit[2]][1 + names.index(m["source"])] += m["amount"]
    for k in [k for k in envs if k not in ("amp", "env2", "env3")]:      # one that is there at once and stays: 1
        e = envs[k]
        if e.get("attack", 0.003) == 0 and e.get("decay") == 0 and e.get("sustain", 1.0) == 1 and e.get("release", 0.08) >= 10:
            del envs[k]
            rest = [{**m, "source": "one" if m["source"] == k else m["source"]} for m in rest]
    extra = [envs.pop(k) for k in ("env4", "env5") if k in envs]
    if not eqs and not extra and layers == 1:
        return None
    if len(eqs) > 8:
        die(f"{name}: {len(eqs)} eqs, the FM-1 engine has 8")
    doc["mod"], doc["env"] = rest, envs
    pans = {o.get("pan", 0.0) for o in doc["osc"]}
    if len(pans) > 1 or any(o.get("unison", {}).get("voices", 1) > 1 and o["unison"].get("spread", 0.6) for o in doc["osc"]):
        die(f"{name}: a layer with eqs is mono in the FM-1 engine, its oscillators are not")
    doc["osc"] = [{**o, "pan": 0.0} for o in doc["osc"]]
    (_, left, right), = seats({"voices": 1, "blend": 0.0, "spread": 0.0}, pans.pop())
    extra = [envelope(f"env{4 + i}", e) for i, e in enumerate(extra)] + [envelope("env", {})] * (2 - len(extra))
    kinds = {"lowpass": "MS_Q_LOW", "highpass": "MS_Q_HIGH", "peak": "MS_Q_PEAK"}
    rows = [braces(kinds[e["shape"]], "{0}", *(float(e[k][0]) for k in ("frequency", "q", "gain_db")), *(braces(*map(float, e[k][1:])) for k in ("frequency", "q", "gain_db"))) for e in eqs]
    return braces(layers, len(eqs), "{0}", left * gain, right * gain, braces(*extra), braces(*(rows or ["{0}"])))


def envelope(at, given):
    return braces(*map(float, take(f"env.{at}", given, attack=0.003, hold=0.0, decay=0.2, sustain=1.0, release=0.08, curve=3.0).values()))


def title(name):                                    # bank_sound has 23 letters for it
    words = name.upper().split("-")
    while len(" ".join(words)) > 23:
        k = max(range(len(words)), key=lambda i: len(words[i]))
        words[k] = words[k][:-1]
    return " ".join(words)


def patch(root, sound, most, name, doc, aux, send, tables, measured, singer=(0, 1)):
    gain = 1.0
    if "layers" in doc:          # one layer: the same as none, but for a send to the aux reverb
        one = dict(doc.pop("layers")[0])
        send = one.pop("send", 0.0)
        doc, level = dict(doc), doc.get("level_db", 0.0) + (one.pop("gain_db", 0.0) if singer[1] == 1 else 0.0)
        gain = 10 ** (one.pop("gain_db", 0.0) / 20)
        doc.pop("level_db", None)
        if doc.get("effects") and aux:
            die(f"{name}: effects after the layers and an aux reverb beside them")
        if one.pop("send_pre", False) and one.get("effects"):
            die(f"{name}: send_pre before effects")
        doc = {**one, **doc, "level_db": level, "effects": one.get("effects", []) + (doc.get("effects") or [])}
        if "level_db" in one:
            die(f"{name}: level_db in the layer")
    mouth = throat(name, doc, singer[1], gain)
    p = take(name, {k: v for k, v in doc.items() if k not in INFO}, range=[0, 127], tables={}, osc=[], sub={}, noise={},
             filter={}, env={}, lfo=[], mod=[], macros=[], voice={}, effects=[], level_db=0.0, velocity=0.8, pitch_bend=1.0)
    for k in ("osc", "lfo", "macros"):
        if len(p[k]) > MAX[k]:
            die(f"{k}: {len(p[k])}, the FM-1 engine has {MAX[k]}")
    c = "y_" + re.sub(r"\W", "_", sound if "/" in sound and not sound.endswith(".json") else name) + (f"_{singer[0]}" if singer[0] else "")
    out = []

    oscs, stereo, wires = [], False, []
    for i, o in enumerate(p["osc"]):
        at = f"osc[{i}]"
        o = take(at, o, table="", position=0.0, reverse=False, level=0.0, pan=0.0, octave=0.0, semi=0.0, fine=0.0, unison={},
                 phase=0.0, random_phase=1.0, fm=0.0, am=0.0, ring=0.0, sync=False, by=0, warp={})
        only(at, o, reverse=False)
        warp = take(f"{at}.warp", o["warp"], mode="", amount=0.0)
        if warp["mode"] not in WARPS:
            die(f"{at}.warp.mode {warp['mode']!r}: the FM-1 engine has {', '.join(WARPS[1:])}")
        wired = o["fm"] or o["am"] or o["ring"] or o["sync"] or any(m["target"] in (f"osc{i + 1}.fm", f"osc{i + 1}.ring") for m in p["mod"])
        frm = o["by"] - 1 if o["by"] else (i + 1) % len(p["osc"])
        if wired and frm == i and len(p["osc"]) == 1 and not o["by"]:
            wired = False        # alone: nothing to modulate it
        if wired and frm == i and o.get("unison", {}).get("voices", 1) > 1:
            die(f"{at}: modulates itself, with unison")
        wires.append((frm, bool(wired), WARPS.index(warp["mode"]), float(warp["amount"])))
        u = take(f"{at}.unison", o["unison"], voices=1, detune=0.2, blend=0.75, spread=0.6, jitter=0.0)
        only(f"{at}.unison", u, jitter=0.0)
        if not 1 <= u["voices"] <= MAX["unison"]:
            die(f"{at}.unison.voices: {u['voices']}, the FM-1 engine has {MAX['unison']}")
        if o["table"] not in p["tables"]:
            die(f"{at}: no table {o['table']!r}")
        spec = json.dumps(p["tables"][o["table"]])
        if spec not in tables:
            t = f"table_{len(tables)}"
            code = modal_c(t, measured) if measured else table_c(t, read_table(root, p["tables"][o["table"]]))
            tables[spec] = next((x for x in tables.values() if x[1].replace(x[0], "T") == code.replace(t, "T")), (t, code))     # two sounds of the same takes: one table
        t = tables[spec][0]
        rows = seats(u, o["pan"])
        stereo |= any(abs(left - right) > 1e-9 for _, left, right in rows)
        oscs.append(([o["position"], o["level"], 12 * o["octave"] + o["semi"] + o["fine"] / 100, u["detune"],
                      o["phase"] % 1, o["random_phase"], u["voices"]], o, t, braces(*(braces(*map(float, r)) for r in rows))))
    needed = {frm for frm, wired, *_ in wires if wired}
    order = []
    while len(order) < len(oscs):                    # one that modulates goes before the one it does that to
        ready = [i for i, (frm, wired, *_) in enumerate(wires) if i not in order and (not wired or frm == i or frm in order)]
        if not ready:
            die("osc: they modulate each other in a circle")
        order.append(ready[0])
    for i, (first, o, t, rows) in enumerate(oscs):
        frm, wired, warp, amount = wires[i]
        other = p["osc"][frm]
        ratio = 2 ** (other.get("octave", 0.0) - o["octave"] + (other.get("semi", 0.0) - o["semi"]) / 12)
        oscs[i] = braces(*first, bool(wired or warp or i in needed), bool(wired or i in needed), frm, i in needed, bool(o["sync"]), warp,
                         float(o["fm"]), float(o["ring"]), float(o["am"]), amount, ratio, f"&{t}", f"{c}_seat_{i}")
        out.append(f"static const ms_seat {c}_seat_{i}[] = {rows};")
    out.append(f"static const ms_osc {c}_osc[] = {{{', '.join(oscs) or '{0}'}}};")

    sub = take("sub", p["sub"], wave="sine", level=0.0, octave=-1.0)
    only("sub", sub, wave="sine")
    noise = take("noise", p["noise"], level=0.0, color="white")
    if noise["color"] not in ("", "white", "pink"):
        die(f"noise.color {noise['color']!r}")
    flt = take("filter", p["filter"], model="off", cutoff=20000.0, resonance=0.0, drive_db=0.0, keytrack=0.0)
    if flt["model"] not in FILTERS:
        die(f"filter.model {flt['model']!r}: the FM-1 engine has {', '.join(FILTERS)}")
    if mouth and (flt["drive_db"] or any(wired or warp for _, wired, warp, _ in wires)):
        die(f"{name}: with eqs the FM-1 engine does not oversample: no drive, no warp, no oscillator that modulates another")
    envs = take("env", p["env"], amp={}, env2={}, env3={})
    envs = [envelope(k, envs[k]) for k in ("amp", "env2", "env3")]
    lfos = []
    for i, l in enumerate(p["lfo"]):
        l = take(f"lfo[{i}]", l, shape="sine", rate=2.0, beats=None, retrigger=True, once=False, delay=0.0, rise=0.0, bipolar=True, phase=0.0)
        if l["beats"]:
            l["rate"] = TEMPO / 60 / l["beats"]
        if l["once"] and not l["retrigger"]:
            die(f"lfo[{i}]: once without retrigger")
        points = 0
        if isinstance(l["shape"], list):
            points = len(l["shape"])
            out.append(f"static const float {c}_lfo_{i}[][2] = {{{', '.join(braces(*map(float, q)) for q in l['shape'])}}};")
            l["shape"] = "drawn"
        elif l["shape"] not in SHAPES or l["shape"] == "drawn":
            die(f"lfo[{i}].shape: the FM-1 engine has {', '.join(SHAPES)}")
        if l["shape"] in ("chaos", "wander") and (l["retrigger"] or l["phase"]):
            die(f"lfo[{i}]: {l['shape']} only with retrigger false and phase 0")
        start = chaos_start(i) if l["shape"] == "chaos" else (0.0,) * 4
        lfos.append(braces(SHAPES.index(l["shape"]), l["retrigger"], l["bipolar"], l["once"], points, *(float(l[k]) for k in ("rate", "delay", "rise", "phase")),
                           braces(*map(float, start)), f"{c}_lfo_{i}" if points else "0"))
    out.append(f"static const ms_lfo {c}_lfo[] = {{{', '.join(lfos) or '{0}'}}};")
    macros = [take("macros", m, name="", value=0.0) for m in p["macros"]]
    names = [m["name"] for m in macros]

    def source(s):
        if s in names:
            return f"MS_S_MACRO + {names.index(s)}"
        if m := re.fullmatch(r"(env|lfo|macro)(\d)", s):
            first, n = {"env": (2, 4 if mouth else 2), "lfo": (1, len(lfos)), "macro": (1, 4)}[m[1]]
            if first <= int(m[2]) < first + n:
                return f"MS_S_ENV{m[2]}" if m[1] == "env" and m[2] > "3" else f"MS_S_{m[1].upper()} + {int(m[2]) - 1}"
        if s in ("one", "velocity", "key", "wheel", "bend", "pressure", "random"):
            return f"MS_S_{s.upper()}"
        die(f"mod source {s!r}")

    def target(s):
        if (m := re.fullmatch(r"osc(\d)\.(position|level|pitch|detune|fm|warp|ring)", s)) and 1 <= int(m[1]) <= len(oscs):
            return f"MS_T_{ {'position': 'POS'}.get(m[2], m[2].upper())} + {int(m[1]) - 1}"
        t = {"pitch": "ALL", "filter.cutoff": "CUTOFF", "filter.resonance": "RES", "sub.level": "SUB", "noise.level": "NOISE", "level": "AMP"}
        return f"MS_T_{t[s]}" if s in t else die(f"mod target {s!r}")

    mods = []
    for i, m in enumerate(p["mod"]):
        m = take(f"mod[{i}]", m, source="", target="", amount=0.0, curve=0.0, via=None)
        only(f"mod[{i}]", m, curve=0.0)
        mods.append(braces(source(m["source"]), source(m["via"]) if m["via"] else "MS_S_ONE", target(m["target"]), float(m["amount"])))
    voice = take("voice", p["voice"], polyphony=8, mono=False, legato=False, glide=0.0)
    voices = 1 if voice["mono"] else max(1, min(voice["polyphony"], most, int(os.environ.get("VOICES", most))))
    if not voice["mono"] and voices < voice["polyphony"]:
        print(f"{name}: polyphony {voice['polyphony']} -> {voices}", file=sys.stderr)

    out.append(f"static const ms_mod {c}_mod[] = {{{', '.join(mods) or '{0}'}}};")
    fx = effects(p["effects"], aux, send) if not singer[0] else ["{0}"]
    out.append(f"static const ms_fx {c}_fx[] = {{{', '.join(fx)}}};")
    if mouth:
        out.append(f"static const ms_throat {c}_throat = {mouth};")
    picture = art.find(sound) if not singer[0] else None
    drawn = art.pack(picture, sound) if picture else b""
    if drawn:
        out.append(f"static const uint32_t {c}_art[] = {{{', '.join(str(int.from_bytes(drawn[i: i + 4], 'little')) + 'u' for i in range(0, len(drawn), 4))}}};")
    fields = {
        "name": json.dumps(title(name)), "id": json.dumps(sound if "/" in sound and not sound.endswith(".json") else f"local/{name}"),
        "macro_name": braces(*(json.dumps(n.upper()) for n in names or [""])),
        "macro": braces(*(float(m["value"]) for m in macros or [{"value": 0}])),
        "n_osc": len(oscs), "n_env": 5 if mouth else 3, "n_lfo": len(lfos), "n_mod": len(mods), "n_macro": len(macros), "n_fx": len(fx),
        "voices": voices, "mono": voice["mono"], "legato": voice["legato"], "stereo": stereo or bool(measured),
        "low": p["range"][0], "high": p["range"][1], "filter": FILTERS.index(flt["model"]),
        "order": braces(*order), "osc": f"{c}_osc",
        "sub_level": float(sub["level"]), "sub_semis": 12.0 * sub["octave"], "noise_level": float(noise["level"]), "pink": noise["color"] == "pink",
        "cutoff": float(flt["cutoff"]), "resonance": float(flt["resonance"]), "drive": 10 ** (flt["drive_db"] / 20),
        "keytrack": float(flt["keytrack"]),
        "env": braces(*envs),
        "lfo": f"{c}_lfo", "mod": f"{c}_mod", "fx": f"{c}_fx", "art": f"{c}_art" if drawn else "0", "art_bytes": len(drawn),
        **({"throat": f"&{c}_throat", "more": "0"} if mouth else {}), "glide": float(voice["glide"]), "gain": 10 ** (p["level_db"] / 20) * 0.35,
        "velocity": float(p["velocity"]), "pitch_bend": float(p["pitch_bend"]),
    }
    body = ",\n".join(f"    .{k} = {v if isinstance(v, str) else int(v) if isinstance(v, (bool, int)) else f32(v)}" for k, v in fields.items())
    return "\n".join(out), f"{{   /* {sound} */\n{body}\n}}"


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    tables, parts = {}, []
    if sys.argv[2] == "--tables":
        for i, name in enumerate(sys.argv[3:]):
            tables[name] = f"own_{i}", table_c(f"own_{i}", read_table(Path(sys.argv[1]), f"yinse:wavetable/{name}"))
    else:
        parts = [convert(Path(sys.argv[1]), sound, tables) for sound in sys.argv[2:]]
    tables = dict(tables.values())
    print("/* by tools/yinse2c.py: do not edit */", "#pragma once", '#include "msynth.h"', '#pragma GCC diagnostic ignored "-Wmissing-field-initializers"        /* a wavetable has no partials; saying so would change its id */',
          *tables.values(),
          "static const ms_named TABLES[] = {" + ", ".join(f"{{{zlib.crc32(code.replace(t, 'T').encode()):#x}u, &{t}}}" for t, code in tables.items()) + "};",
          *(before for before, _ in parts), sep="\n")
    if not parts:
        print(f'#define TABLES_TAG "{zlib.crc32("".join(tables.values()).encode()):08x}"')
    else:
        print("static const ms_patch PATCHES[] = {\n" + ",\n".join(patch for _, patch in parts) + "};")
