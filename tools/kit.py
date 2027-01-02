"""muser's drum kits and drum machines as struck partials and noise, one list for each key, for the engine that plays measured instruments (msmodal.h).

muser plays every piece at three velocities and measures the hits itself (muser yinse extract --kit), so each kind of kit comes the same way: what
rings are its modes, and here the rest of the same recordings becomes noise in octaves, each with a fast and a slow fade. Needs `muser`; what is
measured stays in bank/kits/.
"""
import json
import math
import os
import subprocess
import tempfile
from pathlib import Path

import numpy as np

KEEP = Path(__file__).resolve().parent.parent / "bank/kits"
VERSION, SR, HOP, SIZE = 7, 48000, 240, 480
HITS = (0.3, 0.65, 1.0)
ROOT2 = math.sqrt(0.5)
LINE = 20.0


def read(path):
    data = path.read_bytes()
    at = data.index(b"data") + 8
    x = np.frombuffer(data[at:], "<f4").reshape(-1, 2).astype(float)
    return x[int(np.argmax(abs(x).max(1) > 0.01 * abs(x).max())):]              # from where it is heard


def octaves(x):
    """the energy (both sides' mean square) in the engine's ten octaves, 5 ms apart"""
    power = 0
    frames = (len(x) - SIZE) // HOP
    window = np.hanning(SIZE)
    window /= math.sqrt((window ** 2).sum())
    at = np.arange(frames)[:, None] * HOP + np.arange(SIZE)
    for c in (0, 1):
        power = power + abs(np.fft.rfft(x[at, c] * window, 4 * SIZE, axis=1)) ** 2 / (4 * SIZE) * 2
    f = np.fft.rfftfreq(4 * SIZE, 1 / SR)
    return np.stack([power[:, (f >= 31.25 * 2 ** (k - 0.5)) & (f < 31.25 * 2 ** (k + 0.5))].sum(1) / 2 for k in range(10)])


def fade(layers, floor):
    """[(energy that is left, all there was)] of the same band at each velocity -> t60 of a fast and a slow fade for all, [their levels] that make each"""
    times, tries = 0.02 * 2 ** (np.arange(0, 20) / 2), []
    window = np.hanning(SIZE) ** 2               # a look takes 10 ms: what fades fast began louder than the first one says
    seen_of = np.exp(-13.8155 * np.arange(SIZE) / SR / times[:, None]) @ window / window.sum()
    for left, given in layers:
        first = int(np.argmax(left))             # a gong that swells begins as loud as it gets
        y = left[first:]
        if y[0] <= floor:
            continue
        last = max(4, int(np.argmax(y < max(floor, y[0] * 1e-6))) or len(y))
        y, most = np.maximum(y[:last], 1e-14), np.maximum(given[first: first + last], 1e-14)
        seen = y > 0.05 * most                   # where the modes leave something; elsewhere it says nothing
        seen = np.flatnonzero(seen if seen.mean() > 0.1 else y > 0)
        full = seen_of[:, None] * np.exp(-13.8155 * np.arange(len(y)) * HOP / SR / times[:, None])
        rows, found = (full / y)[:, seen], {}
        for i in range(len(times)):
            for j in range(i, len(times)):
                a, b = rows[i], rows[j]
                aa, bb, ab, sa, sb = a @ a, b @ b, a @ b, a.sum(), b.sum()
                det = aa * bb - ab * ab
                p, q = ((sa * bb - sb * ab) / det, (sb * aa - sa * ab) / det) if i < j and det > 1e-9 * aa * bb else (0.0, sb / bb)
                if p < 0:
                    p, q = 0.0, sb / bb
                if q < 0:
                    p, q = sa / aa, 0.0
                over = np.log((p * full[i] + q * full[j]) / most + 1e-9)           # never more than there is
                found[i, j] = np.abs(np.log(p * a + q * b + 1e-9)).mean() + np.maximum(over, 0).mean(), math.sqrt(p), math.sqrt(q)
        tries.append(found)
    if not tries:
        return None
    i, j = min(tries[0], key=lambda ij: sum(f[ij][0] for f in tries))
    levels = []
    for (left, _), f in zip([x for x in layers if x[0].max() > floor], tries):
        p, q = f[i, j][1:]                       # the shape is fitted in dB, and noise is louder than its dB on average: as much energy as is left
        t = np.arange(len(left) - int(np.argmax(left))) * HOP / SR
        made = (p * p * seen_of[i] * np.exp(-13.8155 * t / times[i]) + q * q * seen_of[j] * np.exp(-13.8155 * t / times[j])).sum()
        k = min(2.0, max(1.0, math.sqrt(left[int(np.argmax(left)):].sum() / max(made, 1e-20))))
        levels.append((p * k, q * k))
    levels = iter(levels)
    return times[i], times[j], [next(levels) if left.max() > floor else (0.0, 0.0) for left, _ in layers]


def modes(stroke, key):
    """what rings at one velocity, and how its pitch falls"""
    base, partials, glide = 440 * 2 ** ((key - 69) / 12), [], (0.0, 0.1)
    for part in stroke["parts"]:
        if part.get("shimmer"):
            continue
        slide = part.get("glide") or {}
        ends = slide.get("semitones", 0.0) * (1 - slide.get("from", 0.0))
        if abs(slide.get("semitones", 0.0)) > abs(glide[0]):
            glide = -slide["semitones"], slide["seconds"]
        pan = (part.get("pan", 0.0) + 1) * math.pi / 4
        for k, (ratio, amp, t60) in enumerate(part["modes"]):
            partials.append({"n": 0, "ratio": part["f0"] * ratio * 2 ** (ends / 12) / base, "amp": 0.25 * part["gain"] * amp * ROOT2, "t60": t60, "fast_amp": 0.0, "fast_t60": 0.02,
                             "beat": 0.0, "beat_cents": 0.0, "left": math.cos(pan) / ROOT2, "right": math.sin(pan) / ROOT2, "start": (part.get("phases") or [0.0] * 999)[k]})
    return partials, glide


def stands_out(x, low, high, t60):
    """how far a line between two pitches is above what is around it in the recording, dB: the peaks of plain noise come to 10 or 15"""
    n = min(len(x), int(SR * min(0.5, max(0.08, 0.5 * t60))))
    power = abs(np.fft.rfft(x[:n].mean(1) * np.hanning(2 * n)[n:], 1 << 16)) ** 2
    at = lambda f: int(f * (1 << 16) / SR)
    return 10 * math.log10(power[at(low * 0.995): at(high * 1.005) + 2].max() / (np.median(power[at(low * 0.84): at(high * 1.19) + 2]) + 1e-20) + 1e-9)


def hits(strokes, sounds, key, most=36):
    """a piece at its velocities: [(modes, noise)], with the noise making up for the modes the engine has no room for"""
    base, rang = 440 * 2 ** ((key - 69) / 12), [modes(stroke, key) for stroke in strokes]
    rows = []                                    # the same mode at each velocity
    for i, (partials, _) in enumerate(rang):
        whole = sum(q["amp"] ** 2 * q["t60"] for q in partials) or 1.0
        for q in partials:
            row = next((r for r in rows if i not in r[1] and abs(r[0] / q["ratio"] - 1) < 0.01), None)
            if row is None:
                rows.append(row := [q["ratio"], {}, 0.0])
            row[1][i] = q
            row[2] = max(row[2], q["amp"] ** 2 * q["t60"] / whole)
    # a cymbal's hiss has peaks too: as partials they would chime. Lines are what stands out, or is most of it; the rest is noise
    def line(ratio, i, q):
        ends = ratio * base, ratio * base * 2 ** (rang[i][1][0] / 12)
        return q["amp"] ** 2 / 2 * q["t60"] / 13.8155 > 0.5 * (sounds[i] ** 2).mean(1).sum() / SR or stands_out(sounds[i], min(ends), max(ends), q["t60"]) > LINE
    rows = [r for r in rows if not 300 < r[0] * base < 20000 or any(line(r[0], i, q) for i, q in r[1].items())]
    rows.sort(key=lambda r: -r[2])
    rang = [([r[1][i] for r in rows[:most] if i in r[1]], glide) for i, (_, glide) in enumerate(rang)]
    layers, top = [], 0.0
    for (partials, (semitones, seconds)), x in zip(rang, sounds):
        given, t, sound = octaves(x), np.arange(len(x)) / SR, np.zeros(len(x))
        turn = t + semitones / 12 * math.log(2) * seconds * (1 - np.exp(-t / seconds))
        for q in partials:
            sound += q["amp"] * np.sin(math.tau * q["ratio"] * base * turn + q["start"]) * 10 ** (-3 * t / q["t60"])
        rings = octaves(np.repeat(sound[:, None], 2, 1))
        layers.append((np.maximum(given - rings, 0.001 * given), given))
        top = max(top, given.sum(0).max())
    bands = [[] for _ in strokes]
    for k in range(10):
        found = fade([(left[k], given[k]) for left, given in layers], top * 1e-9)
        for i, (fast, slow) in enumerate(found[2] if found else []):
            bands[i].append({"hz": 31.25 * 2 ** k, "amp": fast, "t60": found[0], "tail": slow, "tail_t60": found[1], "left": 1.0, "right": 1.0})
    return [(partials, noise, glide) for (partials, glide), noise in zip(rang, bands)]


def keys(pieces):
    """the 27 keys the FM-1 begins on (F3 and up, or octaves from there): the kick and the snare, else as many pieces as they reach"""
    spans = [(53 + 12 * o, 79 + 12 * o) for o in (-2, -1, 0, -3, 1, 2)]
    if {36, 38} <= {k for own in pieces for k in own}:
        return list(spans[0])
    return list(max(spans, key=lambda s: sum(any(s[0] <= k <= s[1] for k in own) for own in pieces)))


def table(file, root):
    doc = json.loads(file.read_text())
    kept = KEEP / f"{file.parent.parent.name}.{file.stem}.{VERSION}.json"
    if kept.exists() and kept.stat().st_mtime > file.stat().st_mtime:
        return json.loads(kept.read_text())
    pieces = [(p.get("keys") or [p["key"]], p.get("chokes") or []) for p in doc["pieces"]]
    keys = sorted({k for own, _ in pieces for k in own})
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(os.environ.get("KIT_HITS", tmp)) / f"{file.parent.parent.name}.{file.stem}"
        tmp.mkdir(parents=True, exist_ok=True)
        (tmp / "kit.yinse.json").exists() or subprocess.run(["muser", "yinse", "extract", "--kit", "--from", f"yinse:{file.resolve()}", "--keys", ",".join(map(str, keys)), "--velocities", ",".join(map(str, HITS)),
                        "--hold", "3", "--notes-dir", tmp / "hits", "-o", tmp / "kit.yinse.json"], check=True, capture_output=True, env={**os.environ, "MUSER_YINSE_PATH": str(root)})
        made, notes = json.loads((tmp / "kit.yinse.json").read_text()), []
        for piece in made["pieces"]:
            key = piece["keys"][0]
            group = next((i + 1 for i, (own, stops) in enumerate(pieces) if stops and key in [*own, *stops]), 0)
            strokes = piece.get("velocities") or [{"at": HITS[-1], "parts": piece["parts"]}]
            near = [min(HITS, key=lambda v: abs(v - stroke["at"])) for stroke in strokes]
            for at, (partials, bands, glide) in zip(near, hits(strokes, [read(tmp / f"hits/{key}_v{v:.2f}.wav") for v in near], key)):
                notes.append({"pitch": float(key), "velocity": at, "partials": partials, "bands": bands, "drop": glide[0], "drop_t60": 6.9 * glide[1], "group": group})
    out = {"notes": notes, "level_db": 0.0}          # what was measured has muser's level already
    KEEP.mkdir(parents=True, exist_ok=True)
    kept.write_text(json.dumps(out))
    return out
