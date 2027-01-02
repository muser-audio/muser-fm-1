// A loop kept in the simulator as the page reads it, and its MIDI file. tests/song_sim.py makes it; bun test ./tests/song.test.js
import { expect, test } from "bun:test";
import { measure } from "../web/bank.js";
import { idOf, parseSong, toMidi } from "../web/song.js";

const bytes = new Uint8Array(await Bun.file(`${import.meta.dir}/../bank/loop.song`).arrayBuffer());
const ids = (await Bun.file(`${import.meta.dir}/../site/library.json`).json()).sounds.filter((s) => s.starter).map((s) => s.id);
// what a MIDI file says: [{ name, events: [[tick, status, a, b]], end }]
function read(b) {
  const v = new DataView(b.buffer), out = [];
  for (let at = 14; at < b.length;) {
    const to = at + 8 + v.getUint32(at + 4), t = { name: "", events: [], tempo: 0 };
    let tick = 0;
    const num = () => { let x = 0; do x = x << 7 | b[at] & 127; while (b[at++] & 128); return x; };
    for (at += 8; at < to;) {
      tick += num();
      if (b[at] === 0xff) {
        const type = b[at + 1]; at += 2;
        const n = num(), d = b.slice(at, at + n); at += n;
        if (type === 3) t.name = new TextDecoder().decode(d);
        if (type === 0x51) t.tempo = d[0] << 16 | d[1] << 8 | d[2];
        if (type === 0x2f) t.end = tick;
      } else { t.events.push([tick, b[at], b[at + 1], b[at + 2]]); at += 3; }
    }
    expect(at).toBe(to);
    out.push(t);
  }
  return out;
}
test("the loop as it was played", () => {
  const song = parseSong(bytes);
  expect(song.bars).toBe(1);
  expect(song.tempo).toBe(120);
  expect(song.sounds.map((s) => s.id).sort()).toEqual([idOf(ids[0]), idOf(ids[1])].sort());
  const first = song.sounds.find((s) => s.id === idOf(ids[0]));
  expect(first.notes.map((x) => x.at % 24)).toEqual([0, 0]);
  expect(first.notes[0].at).toBe(0);
  for (const bad of [bytes.slice(1), bytes.slice(0, -1), new Uint8Array(), new Uint8Array(124)]) expect(parseSong(bad)).toBe(null);
});
test("its MIDI file", () => {
  const song = parseSong(bytes), m = read(toMidi(song, [{ name: "鼓", drums: true }, { name: "BASS" }], "LOOP 1"));
  expect(m.map((t) => t.name)).toEqual(["LOOP 1", "鼓", "BASS"]);
  expect(m[0].tempo).toBe(500000);
  expect(m.every((t) => t.end === 384)).toBe(true);
  song.sounds.forEach((s, i) => expect(m[i + 1].events.filter((e) => e[1] >> 4 === 9).length).toBe(s.notes.length));
  expect(m[1].events.every((e) => (e[1] & 15) === 9) && m[2].events.every((e) => (e[1] & 15) === 0)).toBe(true);
});
test("the same key again, and over the end: each note ends before the next", () => {
  const note = (at, length, velocity = 90) => ({ at, length, key: 60, velocity });
  const [, t] = read(toMidi({ bars: 1, tempo: 90, sounds: [{ id: 1, notes: [note(360, 100), note(0, 200), note(96, 10), note(96, 20, 50)] }] }, [{ name: "X" }], "Y"));
  expect(t.events).toEqual([[0, 0x90, 60, 90], [96, 0x80, 60, 0], [96, 0x90, 60, 90], [106, 0x80, 60, 0], [360, 0x90, 60, 90], [384, 0x80, 60, 0]]);
});
test("the page's loops: each one plays, with sounds of the library, and leaves the lead to the player", async () => {
  const lib = await Bun.file(`${import.meta.dir}/../site/library.json`).json(), known = new Set(lib.sounds.map((s) => s.id)), page = await Bun.file(`${import.meta.dir}/../web/main.js`).text();
  expect(lib.loops.length).toBeGreaterThan(0);
  expect(lib.loops[0].sounds.every((id) => !id || ids.includes(id))).toBe(true);      // the firmware has this one: the starter set must play it
  for (const l of lib.loops) {
    const song = parseSong(Uint8Array.fromBase64(l.song));
    expect(song, l.id).not.toBe(null);
    expect(page, l.id).toContain(`${l.beat}: "`);              // the filter has it
    expect(l.sounds.filter((id) => id && !known.has(id)), l.id).toEqual([]);
    const its = l.sounds.filter(Boolean).map((id) => lib.sounds.find((s) => s.id === id)).map((s) => ({ size: s.bytes, tables: s.tables }));
    expect(measure(its, new Map(Object.entries(lib.tables).map(([id, x]) => [+id, x.bytes])), new Set(lib.engine.tables)).bytes, l.id).toBeLessThan(lib.engine.room);
    expect(song.sounds.find((s) => s.id === idOf(l.sounds[3]))?.notes.length ?? 0, l.id).toBe(0);
  }
});
