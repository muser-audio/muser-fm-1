#!/usr/bin/env -S uv run --python 3.12
# /// script
# requires-python = ">=3.11"
# dependencies = ["mido", "python-rtmidi"]
# ///
"""The CPU load of a connected FM-1 with 0, 1, 2 ... notes held, over USB MIDI: each sound in it, with its own effects.

    uv run tests/load.py NOTES [EFFECTS]        EFFECTS: the delay and the reverb at so many % instead

A line for each sound: the load in % with 0, 1, 2 ... notes (it stops above 85), then the audio blocks that came too late.
"""
import sys
import time
from pathlib import Path

import mido


SOUNDS = [l.strip().partition("=")[0] for l in (Path(__file__).parent.parent / "firmware/sounds.txt").read_text().splitlines() if l[:1] != "#"]


def main(most, effects=None):
    port = next((n for n in mido.get_output_names() if "FM-1" in n), None) or sys.exit("no FM-1")
    out, got = mido.open_output(port), {}
    heard = mido.open_input(port, callback=lambda m: got.__setitem__(m.control, m.value) if m.type == "control_change" else None)
    time.sleep(0.3)

    def cc(control, value):
        out.send(mido.Message("control_change", control=control, value=value))

    try:
        for n, name in enumerate(SOUNDS):
            out.send(mido.Message("program_change", program=n))
            if effects is not None:
                cc(94, round(effects * 1.27))
                cc(91, round(effects * 1.27))
            time.sleep(0.2)
            row = []
            for held in range(most + 1):
                if held:
                    out.send(mido.Message("note_on", note=35 + 5 * held, velocity=100))
                loads = []
                for _ in range(4):
                    time.sleep(0.03)
                    got.clear()
                    cc(119, 0)
                    until = time.time() + 1       # mostly 13 ms, now and then 150: the screen is drawn first
                    while 118 not in got and time.time() < until:
                        time.sleep(0.005)
                    loads.append(got.get(119))
                if None in loads:
                    sys.exit(f"{name}, {held} notes: the FM-1 did not answer")
                row.append(max(loads))
                if row[-1] > 85:
                    break
            cc(123, 0)
            print(f"{name:26}", " ".join(f"{x:3}" for x in row), f"   late {got[118]}", flush=True)
        out.send(mido.Message("program_change", program=0))
    finally:
        cc(123, 0)
        time.sleep(0.1)
        heard.close()


main(*map(int, sys.argv[1:]))
