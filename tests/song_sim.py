#!/usr/bin/env python3
"""In the simulator: a loop of two sounds kept and read by a computer; written to another place, deleted, and broken ones refused. tests/bank_sim.py first.

    FM1B_FLASH=bank/flash.img python3 tests/song_sim.py      -> bank/loop.song, for tests/song.test.js
"""
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / "third_party/fm1-base/tools"))
from fm1_companion import Client, CompanionError, ServeLink  # noqa: E402

SEQ, PLAY, REC = 1 << 9, 1 << 10, 1 << 11
link = ServeLink([str(HERE / "firmware/build/host/muser_host"), "--serve", str(HERE / "firmware/build/host")])
client = Client(link)


def expect(what, value):
    line = link.cmd(f"expect {what} {value}")[-1]
    assert line.startswith("  ok"), line


def press(button, ms=40):
    link.cmd(f"buttons {button}")
    link.run(ms)
    link.cmd("buttons 0")
    link.run(40)


def key(k, ms):
    link.cmd(f"key {k} 100")
    link.run(ms)
    link.cmd(f"key {k} 0")
    link.run(40)


def song(k, ms):
    link.cmd(f"buttons {SEQ}")
    link.run(40)
    key(k, ms)
    link.cmd("buttons 0")
    link.run(40)


link.run(500)
press(REC)
key(7, 200)
link.run(700)
key(9, 200)
link.run(700)
press(REC)
link.cmd("turn 2 1")
link.run(100)
press(REC)
key(11, 400)
press(REC)
expect("loop_sounds", 2)
song(0, 1000)
files = client.files()
assert [f["name"] for f in files] == ["sounds.bank"] + [f"loop-{i}.song" for i in range(1, 9)], files
data = client.read(1)
assert len(data) == 124 + 8 * 3 and client.files()[1]["size"] == len(data)
(HERE / "bank/loop.song").write_bytes(data)
client.write(3, data)
assert client.read(3) == data
expect("songs", 2)
client.delete(1)
expect("songs", 1)
press(PLAY, 1200)
expect("loop", 0)
song(0, 60)                                  # nothing kept there: the one of the firmware
expect("loop_sounds", 3)                     # the lead at the keys has no notes
expect("loop_notes", 178)
press(PLAY, 1200)
expect("loop", 0)
song(4, 60)                                  # the third white key
expect("loop", 4)
expect("loop_notes", 3)


def broken(at, form, value):
    b = bytearray(data)
    struct.pack_into(form, b, at, value)
    return bytes(b)


for bad in (data[:-1], data[:50], data + bytes(8), broken(0, "<I", 1), broken(4, "<H", 100), broken(4, "<H", 0), broken(4, "<H", 384 * 17), broken(6, "<H", 0), broken(8, "<B", 0),
            broken(9, "<B", 6), broken(10, "<B", 4), broken(11, "<B", 4), broken(124, "<H", 384), broken(126, "<H", 0), broken(128, "<B", 128), broken(129, "<B", 0), broken(131, "<B", 3)):
    client.write(5, bad)
    expect("songs", 1)
missing = broken(12 + 28, "<I", 12345)       # a sound this bank does not have: the others play
client.write(5, missing)
expect("songs", 2)
song(7, 60)
expect("loop_sounds", 1)
expect("loop_notes", 2)
try:
    client.write(1, bytes(3809))
    raise SystemExit("3809 bytes taken")
except CompanionError:
    pass
try:
    client.delete(0)
    raise SystemExit("the bank deleted")
except CompanionError:
    pass
link.close()
print("songs kept, read, written, deleted, refused: ok")
