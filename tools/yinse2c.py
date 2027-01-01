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
import sys
import wave
import zlib
from pathlib import Path

import numpy as np

import art

MAX = dict(osc=4, unison=7, lfo=6, macros=4, voices=6)
TOP = 511           # harmonics kept in the brightest rung (muser: 1023); 8 samples a period, 4 in the two brightest rungs
FILTERS = ["off", "lp12", "lp24", "hp12", "hp24", "bp12", "notch"]
FX_RAM, CHORUS_LEN, TEMPO = 57344, 2048, 120        # engine/msfx.h (that has room for one more chorus: mstweak.c); beats are turned into seconds here
SHAPES = ["sine", "triangle", "saw_up", "saw_down", "square", "chaos"]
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
    most = int(most or MAX["voices"])
    if not 1 <= most <= MAX["voices"]:
        die(f"{sound}={most}: 1 to {MAX['voices']} voices")
    file = Path(sound)
    if re.fullmatch(r"[\w-]+/[\w-]+", sound):
        file = root / "instruments/synth" / sound / f"{file.name}.yinse.json"
    elif not sound.endswith(".yinse.json"):
        die(f"{sound!r}: write it as owner/name, or the path of a .yinse.json")
    name = file.name.removesuffix(".yinse.json")
    doc = json.loads(file.read_text())
    aux, send = doc.pop("aux", None) or [], 0.0
    if "layers" in doc:          # one layer: the same as none, but for a send to the aux reverb
        if len(doc["layers"]) > 1:
            die(f"{name}: {len(doc['layers'])} layers, the FM-1 engine has 1")
        one = dict(doc.pop("layers")[0])
        send = one.pop("send", 0.0)
        level = doc.pop("level_db", 0.0) + one.pop("gain_db", 0.0)
        if doc.get("effects") and aux:
            die(f"{name}: effects after the layers and an aux reverb beside them")
        if one.pop("send_pre", False) and one.get("effects"):
            die(f"{name}: send_pre before effects")
        doc = {**one, **doc, "level_db": level, "effects": one.get("effects", []) + (doc.get("effects") or [])}
        if "level_db" in one:
            die(f"{name}: level_db in the layer")
    p = take(name, {k: v for k, v in doc.items() if k not in INFO}, range=[0, 127], tables={}, osc=[], sub={}, noise={},
             filter={}, env={}, lfo=[], mod=[], macros=[], voice={}, effects=[], level_db=0.0, velocity=0.8, pitch_bend=1.0)
    for k in ("osc", "lfo", "macros"):
        if len(p[k]) > MAX[k]:
            die(f"{k}: {len(p[k])}, the FM-1 engine has {MAX[k]}")
    c = "y_" + re.sub(r"\W", "_", name)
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
            tables[spec] = t, table_c(t, read_table(root, p["tables"][o["table"]]))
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
    envs = take("env", p["env"], amp={}, env2={}, env3={})
    envs = [take(f"env.{k}", envs[k], attack=0.003, hold=0.0, decay=0.2, sustain=1.0, release=0.08, curve=3.0)
            for k in ("amp", "env2", "env3")]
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
        elif l["shape"] not in SHAPES:
            die(f"lfo[{i}].shape: the FM-1 engine has {', '.join(SHAPES)}")
        if l["shape"] == "chaos" and (l["retrigger"] or l["phase"]):
            die(f"lfo[{i}]: chaos only with retrigger false and phase 0")
        start = chaos_start(i) if l["shape"] == "chaos" else (0.0,) * 4
        lfos.append(braces(len(SHAPES) if points else SHAPES.index(l["shape"]), l["retrigger"], l["bipolar"], l["once"], points, *(float(l[k]) for k in ("rate", "delay", "rise", "phase")),
                           braces(*map(float, start)), f"{c}_lfo_{i}" if points else "0"))
    out.append(f"static const ms_lfo {c}_lfo[] = {{{', '.join(lfos) or '{0}'}}};")
    macros = [take("macros", m, name="", value=0.0) for m in p["macros"]]
    names = [m["name"] for m in macros]

    def source(s):
        if s in names:
            return f"MS_S_MACRO + {names.index(s)}"
        if m := re.fullmatch(r"(env|lfo|macro)(\d)", s):
            first, n = {"env": (2, 2), "lfo": (1, len(lfos)), "macro": (1, 4)}[m[1]]
            if first <= int(m[2]) < first + n:
                return f"MS_S_{m[1].upper()} + {int(m[2]) - 1}"
        if s in ("velocity", "key", "wheel", "bend", "pressure", "random"):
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
    fx = effects(p["effects"], aux, send)
    out.append(f"static const ms_fx {c}_fx[] = {{{', '.join(fx)}}};")
    picture = Path(__file__).resolve().parent.parent / "art" / f"{sound}.json"
    drawn = art.pack(picture) if "/" in sound and picture.is_file() else b""
    if drawn:
        out.append(f"static const uint32_t {c}_art[] = {{{', '.join(str(int.from_bytes(drawn[i: i + 4], 'little')) + 'u' for i in range(0, len(drawn), 4))}}};")
    fields = {
        "name": json.dumps(name.upper().replace("-", " ")), "id": json.dumps(sound if "/" in sound and not sound.endswith(".json") else f"local/{name}"),
        "macro_name": braces(*(json.dumps(n.upper()) for n in names or [""])),
        "macro": braces(*(float(m["value"]) for m in macros or [{"value": 0}])),
        "n_osc": len(oscs), "n_env": 3, "n_lfo": len(lfos), "n_mod": len(mods), "n_macro": len(macros), "n_fx": len(fx),
        "voices": voices, "mono": voice["mono"], "legato": voice["legato"], "stereo": stereo,
        "low": p["range"][0], "high": p["range"][1], "filter": FILTERS.index(flt["model"]),
        "order": braces(*order), "osc": f"{c}_osc",
        "sub_level": float(sub["level"]), "sub_semis": 12.0 * sub["octave"], "noise_level": float(noise["level"]), "pink": noise["color"] == "pink",
        "cutoff": float(flt["cutoff"]), "resonance": float(flt["resonance"]), "drive": 10 ** (flt["drive_db"] / 20),
        "keytrack": float(flt["keytrack"]),
        "env": braces(*(braces(*map(float, e.values())) for e in envs)),
        "lfo": f"{c}_lfo", "mod": f"{c}_mod", "fx": f"{c}_fx", "art": f"{c}_art" if drawn else "0", "art_bytes": len(drawn),
        "glide": float(voice["glide"]), "gain": 10 ** (p["level_db"] / 20) * 0.35,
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
    print("/* by tools/yinse2c.py: do not edit */", "#pragma once", '#include "msynth.h"', *(code for _, code in tables.values()),
          "static const ms_named TABLES[] = {" + ", ".join(f"{{{zlib.crc32(code.replace(t, 'T').encode()):#x}u, &{t}}}" for t, code in tables.values()) + "};",
          *(before for before, _ in parts), sep="\n")
    if not parts:
        print(f'#define TABLES_TAG "{zlib.crc32("".join(code for _, code in tables.values()).encode()):08x}"')
    else:
        print("static const ms_patch PATCHES[] = {\n" + ",\n".join(patch for _, patch in parts) + "};")
