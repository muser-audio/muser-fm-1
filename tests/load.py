#!/usr/bin/env -S uv run --python 3.12
# /// script
# requires-python = ">=3.11"
# dependencies = ["mido", "python-rtmidi"]
# ///
"""The CPU load of a connected FM-1 with 0, 1, 2 ... notes held, over USB MIDI.

    uv run tests/load.py NOTES [EFFECTS]        EFFECTS: the delay and the reverb at so many % first
"""
import sys
import time

import mido


def main(most, effects=None):
    port = next((n for n in mido.get_output_names() if "FM-1" in n), None) or sys.exit("no FM-1")
    out, got = mido.open_output(port), {}
    heard = mido.open_input(port, callback=lambda m: got.__setitem__(m.control, m.value) if m.type == "control_change" else None)
    time.sleep(0.3)
    if effects is not None:
        for control in (94, 91):
            out.send(mido.Message("control_change", control=control, value=round(effects * 1.27)))
        time.sleep(0.5)
    try:
        for held in range(most + 1):
            if held:
                out.send(mido.Message("note_on", note=43 + 5 * held, velocity=100))
            loads = []
            for _ in range(6):
                time.sleep(0.05)
                got.clear()
                out.send(mido.Message("control_change", control=119, value=0))
                until = time.time() + 1       # mostly 13 ms, now and then 150: the screen is drawn first
                while 118 not in got and time.time() < until:
                    time.sleep(0.005)
                loads.append(got.get(119))
            if None in loads:
                sys.exit(f"{held} notes: the FM-1 did not answer")
            print(f"{held} notes: CPU {max(loads)} %, late blocks {got.get(118)}")
            if max(loads) > 85:
                break
    finally:
        out.send(mido.Message("control_change", control=123, value=0))
        time.sleep(0.1)
        heard.close()


main(*map(int, sys.argv[1:]))
