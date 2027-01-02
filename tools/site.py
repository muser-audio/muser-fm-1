#!/usr/bin/env -S uv run
# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy"]
# ///
"""The page that puts the engine and sounds into an FM-1, as plain files in site/: web/, the sounds of firmware/sounds.txt
(the starter set) and firmware/library.txt in pieces, a clip of each, and the firmware (./build.sh first).

    uv run tools/site.py                     YINSE_ROOT: ../muser-yinse. Needs cc and ffmpeg
    uv run tools/serve.py                    then http://127.0.0.1:8791
"""
import base64
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

import loops

HERE = Path(__file__).resolve().parent.parent
ROOT = Path(os.environ.get("YINSE_ROOT", HERE.parent / "muser-yinse"))
BASE, SITE, TMP = HERE / "third_party/fm1-base", HERE / "site", HERE / "bank/library"
ROOM = 0x45000 - 32
EACH = 24
# clips: (seconds, key, velocity), 0 up
CHORD = [(0, k, 0.8) for k in (48, 55, 60, 64)] + [(2.4, k, 0) for k in (48, 55, 60, 64)]


def line(keys, step, length):
    return sorted([(i * step, k, 0.85) for i, k in enumerate(keys) if k] + [(i * step + length, k, 0) for i, k in enumerate(keys) if k])


PHRASES = {
    "pad": CHORD, "bass": line([36, 36, 48, 36, 39, 36, 43, 46], 0.25, 0.2), "lead": line([60, 63, 67, 70, 72, 70, 67, 63], 0.25, 0.22),
    "keys": line([60, 64, 67, 71], 0.2, 1.2) + [(1.6, 0, 0)], "pluck": line([60, 67, 64, 72, 67, 76, 72, 79], 0.2, 0.18),
    "bell": line([72, 79, 76, 84], 0.35, 0.3), "fx": [(0, 48, 0.9), (2.2, 48, 0)],
    "bow": line([57, 60, 64, 62, 69], 0.5, 0.5), "wind": line([60, 64, 67, 72, 69, 67], 0.4, 0.38), "voice": CHORD,
}
BEAT = [(0, "kick", 0.9), (0, "hat", 0.7), (0.25, "hat", 0.5), (0.5, "snare", 0.9), (0.5, "hat", 0.7), (0.75, "hat", 0.5), (0.875, "kick", 0.7),
        (1, "kick", 0.9), (1, "hat", 0.7), (1.25, "open", 0.7), (1.5, "snare", 0.9), (1.5, "hat", 0.7), (1.75, "snare", 0.4), (1.875, "snare", 0.6), (2, "kick", 1.0), (2, "crash", 0.9)]
GM = {"kick": (36, 35), "snare": (38, 40), "hat": (42, 44), "open": (46, 42), "crash": (49, 57, 55, 51)}
# what measured instruments are, on the page: the first that fits, else their family's
KINDS = [(r"^(drum|kit)/", "drum"), (r"^blow/.*(organ|accordion|harmonium|melodica)", "keys"), (r"^blow/.*(choir|voice)", "voice"), (r"^blow/", "wind"), (r"glasses", "bell"), (r"vibraphone", "bell"), (r"^bow/", "bow"),
         (r"harpsichord", "keys"), (r"^pluck/.*bass", "bass"), (r"^pluck/", "pluck"), (r"^strike/.*(piano|rhodes|wurlitzer|cp80|pianet|tx81z|celesta)", "keys"), (r"^strike/", "bell"), (r"bel-canto", "voice")]


def phrase(kind, doc):
    """(seconds, key, velocity) of a clip: its kind's, on keys it was recorded at; a kit's own pieces"""
    if "pieces" in doc:
        keys = sorted({k for p in doc["pieces"] for k in (p.get("keys") or [p["key"]])})
        if all(any(k in keys for k in GM[name]) for name in ("kick", "snare", "hat")):
            beat = [(t, next((k for k in GM[name] if k in keys), None), v) for t, name, v in BEAT]
        else:
            some = [keys[round(i * (len(keys) - 1) / min(7, max(1, len(keys) - 1)))] for i in range(min(8, len(keys)))]
            beat = [(0.25 * i, some[k % len(some)], 0.9 - 0.2 * (i % 2)) for i, k in enumerate((0, 1, 2, 1, 3, 1, 4, 5, 6, 7))]
        return sorted([b for b in beat if b[1]] + [(t + 0.2, k, 0) for t, k, _ in beat if k], key=lambda b: b[0])
    pitches = [n["pitch"] for n in doc.get("notes", []) if "pitch" in n] if doc["format"] != "muser-yinse-synth" else []
    if not pitches:
        return PHRASES[kind]
    low, high, keys = math.ceil(min(pitches)), math.floor(max(pitches)), sorted({k for _, k, _ in PHRASES[kind] if k})
    shift = min(range(-48, 49, 12), key=lambda s: (sum(max(0, low - k - s, k + s - high) for k in keys), abs(s)))
    return [(t, k and (k + shift + 12 * max(0, math.ceil((low - k - shift - 2) / 12)) - 12 * max(0, math.ceil((k + shift - high - 2) / 12))), v) for t, k, v in PHRASES[kind]]


LICENCES = """What is in muser.fwsc and on this page, and where its source is

muser-fm-1, the synth, the app and the page: MIT OR Apache-2.0    https://github.com/muser-audio/muser-fm-1
The sounds, from muser-yinse                                     https://github.com/muser-audio/muser-yinse
fm1-base, the platform, unchanged: MPL-2.0                       https://github.com/charlesvestal/fm1-base/tree/{rev}
felucca-bsp, in it (bsp/): MPL-2.0, parts Apache-2.0             https://github.com/hugelton/felucca-bsp
JieLi AC79 SDK (the boot files of the package): Apache-2.0, Copyright (c) Zhuhai Jieli Technology Co., Ltd.
                                                                 https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK
Barlow and Barlow Semi Condensed, the letters: SIL OFL 1.1       https://github.com/jpt/barlow

Sounds measured from recordings, and whose these are:
@CREDITS@
CC0-1.0: https://creativecommons.org/publicdomain/zero/1.0/            Unlicense: https://unlicense.org
CC-BY-3.0: https://creativecommons.org/licenses/by/3.0/                CC-BY-4.0: https://creativecommons.org/licenses/by/4.0/
CC-BY-SA-2.5: https://creativecommons.org/licenses/by-sa/2.5/          CC-BY-SA-3.0: https://creativecommons.org/licenses/by-sa/3.0/
CC-BY-SA-4.0: https://creativecommons.org/licenses/by-sa/4.0/          Artistic-2.0: https://opensource.org/license/artistic-2-0
Each of these sounds is under the licence of what it was measured from (-SA: what you make of it too); MIT and Apache-2.0: the texts below, with its author's name.

The full texts follow.
"""


def lines(path):
    return [x for x in (HERE / "firmware" / path).read_text().split("\n") if x and x[0] != "#"]


def run(*command, **more):
    return subprocess.run(list(map(str, command)), check=True, **more)


def main():
    package = HERE / "firmware/build/muser.fwsc"
    if not package.exists():
        sys.exit("site: no firmware yet: ./build.sh")
    shutil.rmtree(SITE, ignore_errors=True)
    shutil.rmtree(TMP, ignore_errors=True)
    TMP.mkdir(parents=True)
    shutil.copytree(HERE / "web", SITE)
    for name in ("fm1ota.js", "fm1pkg.js", "fm1ports.js", "companion/companion.js"):
        (SITE / "lib" / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(BASE / "web" / name, SITE / "lib" / name)
    shutil.copy(BASE / "LICENSE", SITE / "lib/LICENSE")
    shutil.copytree(BASE / "web/fonts", SITE / "fonts")
    rev = run("git", "-C", BASE, "rev-parse", "HEAD", stdout=subprocess.PIPE, text=True).stdout.strip()
    parts = [LICENCES.format(rev=rev)] + [f"\n\n{'=' * 100}\n{p.name}\n{'=' * 100}\n\n{p.read_text()}" for p in
             (HERE / "LICENSE-MIT", HERE / "LICENSE-APACHE", BASE / "LICENSE", BASE / "bsp/NOTICE", BASE / "assets/fonts/Barlow-OFL.txt")]
    (SITE / "licences.txt").write_text("".join(parts))
    shutil.copy(package, SITE / "muser.fwsc")

    # every sound in banks, by the same tools as ./bank.sh, then their pieces
    starter, more = lines("sounds.txt"), lines("library.txt")
    every = starter + more
    groups = [every[k: k + EACH] for k in range(0, len(every), EACH)]

    def convert(to, *args):
        with open(TMP / to, "w") as f:
            run("uv", "run", "-q", HERE / "tools/yinse2c.py", ROOT, *args, stdout=f)

    convert("tables.h", "--tables", *lines("tables.txt"))
    flags = ["cc", "-std=c99", "-O2", f"-I{HERE / 'engine'}", f'-DTABLES_H="{TMP / "tables.h"}"']
    run(*flags, HERE / "tools/preview.c", "-o", TMP / "preview")
    run(*flags, HERE / "tools/show.c", HERE / "engine/msart.c", "-o", TMP / "show")

    def make(g):
        convert(f"{g}.h", *groups[g])
        run(*flags, f'-DPATCH_H="{TMP / f"{g}.h"}"', HERE / "tools/mkbank.c", "-o", TMP / f"mkbank{g}")
        bank = run(TMP / f"mkbank{g}", "all", stdout=subprocess.PIPE).stdout
        (TMP / f"{g}.bank").write_bytes(bank)
        _, layout, _, n, n_tables = struct.unpack_from("<5I", bank)
        found = [bank[at: at + struct.unpack_from("<I", bank, at)[0]] for at in struct.unpack_from(f"<{n + n_tables}I", bank, 20)]
        return layout, [(TMP / f"{g}.bank", i, piece) for i, piece in enumerate(found[:n])], found[n:]

    with ThreadPoolExecutor(8) as pool:
        made = list(pool.map(make, range(len(groups))))
    layout, pieces = made[0][0], [x for _, some, _ in made for x in some]
    for folder in ("sounds", "tables", "clips", "pictures"):
        (SITE / folder).mkdir()
    head = (TMP / "tables.h").read_text()
    own = [int(x, 16) for x in re.findall(r"\{(0x[0-9a-f]+)u, &own_", head)]
    tables = {}
    for piece in (x for _, _, some in made for x in some):
        number = struct.unpack_from("<I", piece, 4)[0]
        (SITE / "tables" / f"{number:08x}").write_bytes(piece)
        tables[number] = {"bytes": len(piece), "crc": zlib.crc32(piece)}

    def notes(played):
        return ("".join(f"{t} {k} {v}\n" for t, k, v in played) + f"{played[-1][0] + 1.4} 0 0\n").encode()

    def show(bank, i, played, to):                   # the picture as it moves with the clip, and a still of its middle
        film = run(TMP / "show", bank, i, input=notes(played), stdout=subprocess.PIPE).stdout
        raw = ["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "240x240", "-r", 30, "-i", "-"]
        run(*raw, "-c:v", "libx264", "-crf", 20, "-pix_fmt", "yuv420p", "-movflags", "+faststart", f"{to}.mp4", input=film)
        middle = len(film) // 172800 * 6 // 10 * 172800
        run(*raw, "-frames:v", 1, f"{to}.png", input=film[middle: middle + 172800])

    def clip(bank, i, played, to):
        x = np.frombuffer(run(TMP / "preview", bank, i, input=notes(played), stdout=subprocess.PIPE).stdout, "<f4").reshape(-1, 2)
        if not 1e-3 < abs(x).max() < np.inf:         # (not a number: false too)
            sys.exit(f"site: {to.name}: silent or broken")
        fade = np.minimum(1, np.arange(len(x))[::-1] / 13230)[:, None]
        x = x * fade * 0.7 / max(abs(x).max(), 1e-3)
        run("ffmpeg", "-v", "error", "-y", "-f", "f32le", "-ar", 44100, "-ac", 2, "-i", "-", "-c:a", "libopus", "-b:a", "64k", to, input=x.astype("<f4").tobytes())

    sounds, jobs, films, credits = [], [], [], []
    for at, (bank, i, piece) in enumerate(pieces):
        ident = piece[24:64].split(b"\0")[0].decode()
        folder = ROOT / "instruments/synth" / ident
        folder = folder if folder.is_dir() else ROOT / "instruments" / ident
        doc = json.loads((folder / f"{folder.name}.yinse.json").read_text())
        meta = json.loads((folder / "meta.json").read_text())
        source = meta.get("source", {})
        about = doc if doc["format"] == "muser-yinse-synth" else meta
        kind = next((k for of, k in KINDS if re.search(of, ident)), doc.get("kind"))
        if doc["format"] != "muser-yinse-synth":                 # measured from recordings: their licence goes with it
            credits.append(f"{ident}: measured from {source['title']} by {source['author']}, {source['license']}, changed (partials and noise)\n" +
                           "".join(f"    {source[k]}\n" for k in ("url", "license_note") if source.get(k)))
        stem = ident.replace("/", ".")
        (SITE / "sounds" / stem).write_bytes(piece)
        played = phrase(kind, doc) if kind in PHRASES or kind == "drum" else sys.exit(f"site: {ident}: no clip for kind {kind!r}")
        jobs.append((bank, i, played, SITE / "clips" / f"{stem}.ogg"))
        drawn = struct.unpack_from("<I", piece, 4)[0] != 0
        if drawn:
            films.append((bank, i, played, SITE / "pictures" / stem))
        used = [t for t in dict.fromkeys(struct.unpack_from("<4I", piece, 8)) if t]
        sounds.append({"id": ident, "name": piece[64:88].split(b"\0")[0].decode(), "zh": about.get("zh", ""), "about": about.get("description", ""),
                       "kind": kind, "license": source.get("license", ""), "bytes": len(piece), "crc": zlib.crc32(piece),
                       "tables": used, "picture": drawn, "starter": at < len(starter)})
    run(*flags, HERE / "tools/loop.c", "-o", TMP / "loop")
    where, songs, turns = {s["id"]: p[:2] for s, p in zip(sounds, pieces)}, [], []
    for one in loops.LOOPS:
        ids, data = loops.song(one)
        (TMP / f"{one[0]}.song").write_bytes(data)
        turns.append([TMP / "loop", TMP / f"{one[0]}.song", *(x for i in ids for x in (where[i] if i else ("-", 0)))])
        songs.append({"id": one[0], "name": one[1], "zh": one[2], "beat": one[3], "style": one[4], "sounds": ids, "song": base64.b64encode(data).decode()})

    def turn(command):                               # a loop once round, as it goes on
        x = np.frombuffer(run(*command, stdout=subprocess.PIPE).stdout, "<f4")
        if not 1e-3 < abs(x).max() < np.inf:
            sys.exit(f"site: {command[1].name}: silent or broken")
        run("ffmpeg", "-v", "error", "-y", "-f", "f32le", "-ar", 44100, "-ac", 2, "-i", "-", "-c:a", "libopus", "-b:a", "80k", SITE / "clips" / f"loop.{command[1].stem}.ogg", input=(x * 0.8 / abs(x).max()).astype("<f4").tobytes())

    text = (SITE / "licences.txt").read_text()
    (SITE / "licences.txt").write_text(text.replace("@CREDITS@", "".join(credits)))
    with ThreadPoolExecutor(8) as pool:
        list(pool.map(lambda job: clip(*job), jobs))
        list(pool.map(lambda film: show(*film), films))
        list(pool.map(turn, turns))
    app = (HERE / "firmware/app.h").read_text()
    engine = {"package": "muser.fwsc", "muser": re.search(r'"muser=(\d+);', app)[1],
              "tablesTag": re.search(r'TABLES_TAG "(\w+)"', head)[1], "layout": layout, "tables": own, "room": ROOM}
    (SITE / "library.json").write_text(json.dumps({"engine": engine, "sounds": sounds, "loops": songs, "tables": tables}, ensure_ascii=False, indent=1))
    print(f"site: {len(sounds)} sounds, {len(songs)} loops, {len(tables)} tables, {sum(f.stat().st_size for f in SITE.rglob('*') if f.is_file()) / 1e6:.1f} MB")


main()
