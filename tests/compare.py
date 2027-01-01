#!/usr/bin/env -S uv run
# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy"]
# ///
"""Play the same notes on muser and on the C engine and compare them. Both play the sound without its random start
phases: two different dice never give the same wave. A sound with white noise is compared twice: without it (1 dB), and
with it, all notes together, where the dice alone make some dB in a band (4 dB: that one only catches noise far off).

    uv run tests/compare.py YINSE_ROOT cloudbeer/restless-bass [OUT_DIR]
"""
import json
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent.parent
SR = 44100
# beats at 120 BPM: (key, start, length, velocity); alone, tied, high, soft
NOTES = [(36, 0, 1, 0.8), (36, 1.5, 0.5, 1.0), (43, 2, 0.5, 0.8), (48, 3, 0.5, 0.4), (60, 4, 1, 0.8), (28, 5.5, 1.5, 0.9)]


def main(root, sound, out, hush=False):
    out = Path(out)
    name = sound.split("/")[1]
    doc = json.loads((Path(root) / "instruments/synth" / sound / f"{name}.yinse.json").read_text())
    parts = [doc, *doc.get("layers", [])]
    for o in (o for part in parts for o in part.get("osc", [])):
        o["random_phase"] = 0.0
    for part in parts:           # the same for what is random from note to note
        if "mod" in part:
            dice = {"random"} | {f"lfo{i + 1}" for i, l in enumerate(part.get("lfo", [])) if l.get("shape") == "wander"}
            part["mod"] = [m for m in part["mod"] if not dice & {m["source"], m.get("via")}]
    noisy = any(part.get("noise") for part in parts) and not hush
    for part in parts if hush else []:
        part.pop("noise", None)
        if "mod" in part:
            part["mod"] = [m for m in part["mod"] if not m["target"].startswith("noise")]
    same = (out / f"{name}.yinse.json").resolve()
    same.write_text(json.dumps(doc))
    (out / "patch.h").write_text(subprocess.run(["uv", "run", "-q", HERE / "tools/yinse2c.py", root, same], check=True, capture_output=True, text=True).stdout)
    subprocess.run(["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", f'-DPATCH_H="{out / "patch.h"}"',
                    f"-I{HERE / 'engine'}", HERE / "tests/render.c", "-o", out / "render"], check=True)
    events = sorted([(round(t * SR / 2), 1, "on", k, v) for k, t, _, v in NOTES] + [(round((t + n) * SR / 2), 0, "off", k, 0) for k, t, n, _ in NOTES])
    text = "".join(f"{f} {w} {k} {v}\n" for f, _, w, k, v in events) + f"{4 * SR} end 0 0\n"
    raw = subprocess.run([out / "render"], input=text.encode(), check=True, capture_output=True).stdout
    mine = np.frombuffer(raw, "<f4").reshape(-1, 2).astype(float)
    project = {"schema_version": 1, "name": "compare", "tempo": 120.0, "time_signature": {"numerator": 4, "denominator": 4},
               "master_gain_db": 0.0, "master_effects": [], "tracks": [{"name": "a", "instrument": f"yinse:{same}", "gain_db": 0.0,
               "pan": 0.0, "muted": False, "effects": [], "clips": [{"start": 0.0, "length": 8.0, "notes": [
                   {"pitch": k, "start": t, "length": n, "velocity": v} for k, t, n, v in NOTES]}]}]}
    (out / "p.json").write_text(json.dumps(project))
    subprocess.run(["muser", "render", out / "p.json", "-o", out / f"{name}-muser.wav", "--sample-rate", str(SR), "--tail", "1", "--stems", out / "stems"], check=True, capture_output=True)
    with wave.open(str(next((out / "stems").glob("*.wav")))) as w:
        b = np.frombuffer(w.readframes(w.getnframes()), "u1").reshape(-1, 3)          # 24 bits: the mix has 16, too few for a soft sound
        ref = (np.pad(b, ((0, 0), (1, 0))).copy().view("<i4") / 2 ** 31).reshape(-1, w.getnchannels())[:, [0, -1]]
    ref = ref * np.sqrt(2)          # a track in the middle sits at -3.01 dB (muser's pan_gains): the mixer, not the synth
    with wave.open(str(out / f"{name}-fm1.wav"), "wb") as w:
        w.setparams((2, 2, SR, 0, "NONE", ""))
        w.writeframes((np.clip(mine, -1, 1) * 32767).astype("<i2").tobytes())
    n = min(len(ref), len(mine))
    ref, mine = ref[:n], mine[:n]
    lag = max(range(-64, 65), key=lambda d: np.vdot(ref[1000:n - 1000], mine[1000 + d: n - 1000 + d]))
    print(f"lag {lag} samples, peak {abs(mine).max():.3f}")
    worst, whole = 0.0, {}
    edges = [60, 250, 1000, 4000, 12000]
    for k, t, length, _ in NOTES:
        a, b = int(t * SR / 2), int((t + length) * SR / 2)
        x, y = ref[a + max(-lag, 0): b + max(-lag, 0)], mine[a + max(lag, 0): b + max(lag, 0)]
        m = min(len(x), len(y))
        x, y = x[:m], y[:m]
        X, Y = (abs(np.fft.rfft(z * np.hanning(m)[:, None], axis=0)) ** 2 for z in (x, y))
        f = np.fft.rfftfreq(m, 1 / SR)
        bands = []
        for lo, hi in zip([20] + edges, edges + [20000]):
            s = (f >= lo) & (f < hi)
            whole.setdefault(lo, []).append((X[s].sum(), Y[s].sum()))
            if X[s].sum() > X.sum() * 1e-6:          # quieter than -60 dB: not heard
                bands += list(10 * np.log10(Y[s].sum(0) / X[s].sum(0)))      # left, right
        worst = max(worst, max(map(abs, bands)))
        print(f"key {k}: residual {10 * np.log10(((x - y) ** 2).sum() / (x ** 2).sum()):6.1f} dB, bands", " ".join(f"{d:+.2f}" for d in bands))
    print(f"worst band {worst:.2f} dB")
    if noisy:
        sums = [np.sum(v, axis=0) for v in whole.values()]
        worst = max(abs(10 * np.log10(y / x)) for x, y in sums if x > 1e-6 * sum(x for x, _ in sums))
        print(f"with the noise, all notes together: worst band {worst:.2f} dB")
        print("without the noise:")
        return main(root, sound, out, True) and worst < 4.0
    return worst < 1.0


if __name__ == "__main__":
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    if len(sys.argv) == 4:
        ok = main(*sys.argv[1:])
    else:
        with tempfile.TemporaryDirectory() as d:
            ok = main(*sys.argv[1:], d)
    sys.exit(not ok)
