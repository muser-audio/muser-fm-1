#!/usr/bin/env -S uv run
# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy"]
# ///
"""Instruments measured from recordings (partials, no wavetables): the same notes on muser and on the C engine, one line for each instrument.
The engine has fewer partials and plays the nearest recorded pitch, so it is near, not the same: a third-octave spectrum in 40 ms steps,
down to 60 dB below each note's top, averaged; the same of the whole note at once ("tone": what swells at random can only be compared so); and
the level of the whole note. A held one and a drum are judged by their tone, a drum more loosely: its noise has one level an octave.

    uv run tests/measured.py YINSE_ROOT OUT_DIR strike/vcsl/marimba ...
"""
import json
import os
import subprocess
import sys
import wave
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent.parent
SR, EACH, HELD = 44100, 2.5, 1.8
CENTRES = 50 * 2 ** (np.arange(26) / 3)


def spectrum(x):
    size, rows = int(0.04 * SR), []
    f = np.fft.rfftfreq(8192, 1 / SR)
    for s in range(0, int(2.3 * SR) - size, size):
        power = abs(np.fft.rfft(x[s: s + size].mean(1) * np.hanning(size), 8192)) ** 2
        rows.append([power[(f >= c / 2 ** (1 / 6)) & (f < c * 2 ** (1 / 6))].sum() for c in CENTRES])
    return np.array(rows)


def compare(root, out, sound):
    out = Path(out) / sound.replace("/", ".")
    out.mkdir(parents=True, exist_ok=True)
    file = Path(root) / "instruments" / sound / f"{sound.split('/')[-1]}.yinse.json"
    doc = json.loads(file.read_text())
    drums = "pieces" in doc
    pitches = sorted({(p.get("keys") or [p["key"]])[0] for p in doc["pieces"]} if drums else {n["pitch"] for n in doc["notes"] if not n.get("articulation")})
    keys = [round(pitches[round(i * (len(pitches) - 1) / 4)]) for i in range(5)]
    notes = [(k, v) for v in (0.3, 0.6, 0.9) for k in keys] + [(k + 1, 0.75) for k in ([] if drums else keys[1:4])]
    made = subprocess.run(["uv", "run", "-q", HERE / "tools/yinse2c.py", root, sound], capture_output=True, text=True)
    if made.returncode:
        return sound, None, False, made.stderr.strip().split("\n")[-1]
    (out / "patch.h").write_text(made.stdout)
    subprocess.run(["cc", "-std=c99", "-O2", f'-DPATCH_H="{out / "patch.h"}"', f"-I{HERE / 'engine'}",
                    HERE / "tests/render.c", "-o", out / "render"], check=True)
    events = sorted([(round(i * EACH * SR), 1, "on", k, v) for i, (k, v) in enumerate(notes)] +
                    [(round((i * EACH + HELD) * SR), 0, "off", k, 0) for i, (k, _) in enumerate(notes)])
    text = "".join(f"{f} {w} {k} {v}\n" for f, _, w, k, v in events) + f"{round(len(notes) * EACH * SR)} end 0 0\n"
    mine = np.frombuffer(subprocess.run([out / "render"], input=text.encode(), check=True, capture_output=True).stdout, "<f4").reshape(-1, 2).astype(float)
    project = {"schema_version": 1, "name": "c", "tempo": 60.0, "time_signature": {"numerator": 4, "denominator": 4}, "master_gain_db": 0.0,
               "master_effects": [], "tracks": [{"name": "a", "instrument": f"yinse:{file.resolve()}", "gain_db": 0.0, "pan": 0.0, "muted": False,
               "effects": [], "clips": [{"start": 0.0, "length": len(notes) * EACH, "notes": [
                   {"pitch": k, "start": i * EACH, "length": HELD, "velocity": v} for i, (k, v) in enumerate(notes)]}]}]}
    (out / "p.json").write_text(json.dumps(project))
    subprocess.run(["muser", "render", out / "p.json", "-o", out / "mix.wav", "--sample-rate", str(SR), "--tail", "1", "--stems", out / "stems"],
                   check=True, capture_output=True, env={**os.environ, "MUSER_YINSE_PATH": str(root)})
    with wave.open(str(next((out / "stems").glob("*.wav")))) as w:
        b = np.frombuffer(w.readframes(w.getnframes()), "u1").reshape(-1, 3)
        ref = (np.pad(b, ((0, 0), (1, 0))).copy().view("<i4") / 2 ** 31).reshape(-1, w.getnchannels())[:, [0, -1]] * np.sqrt(2)
    off, tone, level = [], [], []
    for i in range(len(notes)):
        a, b = (x[int(i * EACH * SR): int((i + 1) * EACH * SR)] for x in (ref, mine))
        A, B = spectrum(a), spectrum(b)
        off.append(abs(np.subtract(*(10 * np.log10(np.maximum(z / A.max(), 1e-6)) for z in (A, B)))).mean())
        A, B = A.sum(0), B.sum(0)
        tone.append(abs(np.subtract(*(10 * np.log10(np.maximum(z / z.max(), 1e-5 if not drums else 3e-4)) for z in (A, B)))).mean())
        level.append(10 * np.log10((b ** 2).sum() / (a ** 2).sum()))
    return sound, (float(np.mean(off)), float(np.mean(tone)), float(np.median(level)), float(np.ptp(level)), float(abs(mine).max())), drums or "held" in doc["format"], ""


if __name__ == "__main__":
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    bad = 0
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        for sound, n, held, why in pool.map(lambda s: compare(sys.argv[1], sys.argv[2], s), sys.argv[3:]):
            level = n[2] + 6.0 if n else 0           # the FM-1's measured sounds are 6 dB below muser's: room for chords
            drum = sound.split("/")[0] in ("drum", "kit")
            wrong = not n or not n[1 if held else 0] <= (6.5 if drum else 4) or abs(level) > (3 if drum else 2) or n[3] > (21 if drum else 9) or n[4] > 1
            bad += wrong
            print(f"{'BAD' if wrong else 'ok ':3} {sound:44}", f"spectrum {n[0]:4.1f} tone {n[1]:4.1f} dB, level {level:+5.1f} dB over {n[3]:4.1f}, peak {n[4]:.2f}" if n else why, flush=True)
    sys.exit(bad > 0)
