#!/usr/bin/env python3
"""In the simulator: a bank sent over USB as to an FM-1, and a flash image with it for the scripted tests.

    ./bank.sh cloudbeer/restless-bass cloudbeer/arp-pluck && ./build.sh --host && python3 tests/bank_sim.py      (any bank; basic.txt wants these two)
    FM1B_FLASH=bank/flash.img firmware/build/host/muser_host firmware/tests/basic.txt firmware/build/host
"""
import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HERE / "third_party/fm1-base/tools"))
from fm1_companion import Client, CompanionError, ServeLink  # noqa: E402

AT, ROOM = 0x97000, 0x45000 - 32
bank = (HERE / "bank/sounds.bank").read_bytes()
count = struct.unpack_from("<I", bank, 12)[0]
link = ServeLink([str(HERE / "firmware/build/host/muser_host"), "--serve", str(HERE / "firmware/build/host")])
client = Client(link)


def expect(what, value):
    line = link.cmd(f"expect {what} {value}")[-1]
    assert line.startswith("  ok"), line


def send(data, **how):
    try:
        client.write(0, data, **how)
    except CompanionError as e:
        return str(e)
    link.run(50)


link.run(300)
expect("sounds", 0)
link.cmd("key 7 100")                        # without a bank: silence, no crash
link.run(50)
expect("sounding", 0)
link.cmd("key 7 0")
link.cmd("turn 2 1")
link.run(50)
assert send(bank) is None
expect("sounds", count)
assert client.read(0) == bank
link.cmd("midi 64309009")     # a note on, held while the next bank comes
link.run(50)
expect("sounding", 1)
send(bank[:-4] + b"\1\2\3\4", stop_after=len(bank) // 2)       # cut short: no bank, and silence
link.run(50)
expect("sounds", 0)
expect("sounding", 0)
assert send(bank) is None                    # and then the whole one
expect("sounds", count)
assert send(bank[:4] + b"\0\0\0\0" + bank[8:]) is None     # for another engine: refused when it is opened
expect("sounds", 0)
assert send(bytes(ROOM + 1))                 # too big
assert send(bank) is None
expect("sounds", count)
link.cmd("midi 64309009")
link.run(50)
expect("sounding", 1)
link.close()

head = struct.pack("<4I", 0x31464D46, 1, len(bank), zlib.crc32(bank))       # device/companion.c's pf_head_t
flash = bytearray(b"\xff" * 0x100000)
flash[AT:AT + 32 + len(bank)] = (head + struct.pack("<I", zlib.crc32(head))).ljust(32, b"\xff") + bank
(HERE / "bank/flash.img").write_bytes(flash)
print(f"{count} sounds sent, cut short, refused and sent again: ok")
