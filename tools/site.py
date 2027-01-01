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
import json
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

HERE = Path(__file__).resolve().parent.parent
ROOT = Path(os.environ.get("YINSE_ROOT", HERE.parent / "muser-yinse"))
BASE, SITE, TMP = HERE / "third_party/fm1-base", HERE / "site", HERE / "bank/library"
ROOM = 0x45000 - 32
# clips: (seconds, key, velocity), 0 up
CHORD = [(0, k, 0.8) for k in (48, 55, 60, 64)] + [(2.4, k, 0) for k in (48, 55, 60, 64)]


def line(keys, step, length):
    return sorted([(i * step, k, 0.85) for i, k in enumerate(keys) if k] + [(i * step + length, k, 0) for i, k in enumerate(keys) if k])


PHRASES = {
    "pad": CHORD, "bass": line([36, 36, 48, 36, 39, 36, 43, 46], 0.25, 0.2), "lead": line([60, 63, 67, 70, 72, 70, 67, 63], 0.25, 0.22),
    "keys": line([60, 64, 67, 71], 0.2, 1.2) + [(1.6, 0, 0)], "pluck": line([60, 67, 64, 72, 67, 76, 72, 79], 0.2, 0.18),
    "bell": line([72, 79, 76, 84], 0.35, 0.3), "fx": [(0, 48, 0.9), (2.2, 48, 0)],
}


LICENCES = """What is in muser.fwsc and on this page, and where its source is

muser-fm1, the synth, the app and the page: MIT OR Apache-2.0    https://github.com/muser-audio/muser-fm-1
The sounds, from muser-yinse                                     https://github.com/muser-audio/muser-yinse
fm1-base, the platform, unchanged: MPL-2.0                       https://github.com/charlesvestal/fm1-base/tree/{rev}
felucca-bsp, in it (bsp/): MPL-2.0, parts Apache-2.0             https://github.com/hugelton/felucca-bsp
JieLi AC79 SDK (the boot files of the package): Apache-2.0, Copyright (c) Zhuhai Jieli Technology Co., Ltd.
                                                                 https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK
Barlow and Barlow Semi Condensed, the letters: SIL OFL 1.1       https://github.com/jpt/barlow

Sounds measured from recordings, and whose these are:
@CREDITS@CC-BY-3.0: https://creativecommons.org/licenses/by/3.0/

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
    about = json.loads((HERE / "firmware/build/firmware.json").read_text())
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

    # every sound in one big bank, by the same tools as ./bank.sh, then its pieces
    starter, more = lines("sounds.txt"), lines("library.txt")
    for to, args in ("tables.h", ["--tables", *lines("tables.txt")]), ("patch.h", starter + more):
        with open(TMP / to, "w") as f:
            run("uv", "run", "-q", HERE / "tools/yinse2c.py", ROOT, *args, stdout=f, stderr=subprocess.DEVNULL)
    flags = ["cc", "-std=c99", "-O2", f"-I{HERE / 'engine'}", f'-DTABLES_H="{TMP / "tables.h"}"', f'-DPATCH_H="{TMP / "patch.h"}"']
    run(*flags, HERE / "tools/mkbank.c", "-o", TMP / "mkbank")
    run(*flags, HERE / "tools/preview.c", "-o", TMP / "preview")
    run(*flags, HERE / "tools/show.c", HERE / "engine/msart.c", "-o", TMP / "show")
    bank = run(TMP / "mkbank", "all", stdout=subprocess.PIPE).stdout
    (TMP / "all.bank").write_bytes(bank)
    _, layout, _, n, n_tables = struct.unpack_from("<5I", bank)
    pieces = []
    for at in struct.unpack_from(f"<{n + n_tables}I", bank, 20):
        pieces.append(bank[at: at + struct.unpack_from("<I", bank, at)[0]])
    for folder in ("sounds", "tables", "clips", "pictures"):
        (SITE / folder).mkdir()
    made = (TMP / "tables.h").read_text()
    own = [int(x, 16) for x in re.findall(r"\{(0x[0-9a-f]+)u, &own_", made)]
    tables = {}
    for piece in pieces[n:]:
        number = struct.unpack_from("<I", piece, 4)[0]
        (SITE / "tables" / f"{number:08x}").write_bytes(piece)
        tables[number] = {"bytes": len(piece), "crc": zlib.crc32(piece)}

    def notes(kind):
        return ("".join(f"{t} {k} {v}\n" for t, k, v in PHRASES[kind]) + f"{PHRASES[kind][-1][0] + 1.4} 0 0\n").encode()

    def show(i, kind, to):                   # the picture as it moves with the clip, and a still of its middle
        film = run(TMP / "show", TMP / "all.bank", i, input=notes(kind), stdout=subprocess.PIPE).stdout
        raw = ["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "240x240", "-r", 30, "-i", "-"]
        run(*raw, "-c:v", "libx264", "-crf", 20, "-pix_fmt", "yuv420p", "-movflags", "+faststart", f"{to}.mp4", input=film)
        middle = len(film) // 172800 * 6 // 10 * 172800
        run(*raw, "-frames:v", 1, f"{to}.png", input=film[middle: middle + 172800])

    def clip(i, kind, to):
        x = np.frombuffer(run(TMP / "preview", TMP / "all.bank", i, input=notes(kind), stdout=subprocess.PIPE).stdout, "<f4").reshape(-1, 2)
        fade = np.minimum(1, np.arange(len(x))[::-1] / 13230)[:, None]
        x = x * fade * 0.7 / max(abs(x).max(), 1e-3)
        run("ffmpeg", "-v", "error", "-y", "-f", "f32le", "-ar", 44100, "-ac", 2, "-i", "-", "-c:a", "libopus", "-b:a", "64k", to, input=x.astype("<f4").tobytes())

    sounds, jobs, films, credits = [], [], [], []
    for i, piece in enumerate(pieces[:n]):
        ident = piece[24:64].split(b"\0")[0].decode()
        folder = ROOT / "instruments/synth" / ident
        folder = folder if folder.is_dir() else ROOT / "instruments" / ident
        doc = json.loads((folder / f"{folder.name}.yinse.json").read_text())
        meta = json.loads((folder / "meta.json").read_text())
        source = meta.get("source", {})
        if doc.get("format") == "muser-yinse-modal":             # measured from recordings: their licence goes with it
            doc = {**meta, "kind": "keys"}
            credits.append(f"{ident}: measured from {source['title']} by {source['author']}, {source['license']}, changed (fewer partials)\n    {source['url']}\n")
        stem = ident.replace("/", ".")
        (SITE / "sounds" / stem).write_bytes(piece)
        kind = doc["kind"] if doc.get("kind") in PHRASES else sys.exit(f"site: {ident}: no clip for kind {doc.get('kind')!r}")
        jobs.append((i, kind, SITE / "clips" / f"{stem}.ogg"))
        drawn = struct.unpack_from("<I", piece, 4)[0] != 0
        if drawn:
            films.append((i, kind, SITE / "pictures" / stem))
        used = [t for t in dict.fromkeys(struct.unpack_from("<4I", piece, 8)) if t]
        sounds.append({"id": ident, "name": piece[64:88].split(b"\0")[0].decode(), "zh": doc.get("zh", ""), "about": doc.get("description", ""),
                       "kind": kind, "license": source.get("license", ""), "bytes": len(piece), "crc": zlib.crc32(piece),
                       "tables": used, "picture": drawn, "starter": i < len(starter)})
    text = (SITE / "licences.txt").read_text()
    (SITE / "licences.txt").write_text(text.replace("@CREDITS@", "".join(credits)))
    with ThreadPoolExecutor(8) as pool:
        list(pool.map(lambda job: clip(*job), jobs))
        list(pool.map(lambda film: show(*film), films))
    app = (HERE / "firmware/app.h").read_text()
    engine = {"package": "muser.fwsc", "product": about.get("identity") or "FM-1_8700", "version": about.get("version", ""), "muser": re.search(r'"muser=(\d+);', app)[1],
              "tablesTag": re.search(r'TABLES_TAG "(\w+)"', made)[1], "layout": layout, "tables": own, "room": ROOM}
    (SITE / "library.json").write_text(json.dumps({"engine": engine, "sounds": sounds, "tables": tables}, ensure_ascii=False, indent=1))
    print(f"site: {n} sounds, {n_tables} wavetables, {sum(f.stat().st_size for f in SITE.rglob('*') if f.is_file()) / 1e6:.1f} MB")


main()
