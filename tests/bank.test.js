// The page's banks are the ones bank.sh makes, byte for byte. ./bank.sh && uv run tools/site.py && bun test ./tests/bank.test.js
import { expect, test } from "bun:test";
import { compose, measure, parse } from "../web/bank.js";

const read = async (path) => new Uint8Array(await Bun.file(`${import.meta.dir}/../${path}`).arrayBuffer());
const lib = await Bun.file(`${import.meta.dir}/../site/library.json`).json();
const own = new Set(lib.engine.tables), sizes = new Map(Object.entries(lib.tables).map(([id, t]) => [Number(id), t.bytes]));
const made = await read("bank/sounds.bank"), bank = parse(made);

test("taken apart and put together: the same bytes", () => {
  const order = compose(bank.layout, bank.sounds.map((s) => s.bytes), bank.tables, own);
  expect(Buffer.compare(order, made)).toBe(0);
});
test("from the library's pieces: the same bytes, and as large as the page says", async () => {
  const sounds = lib.sounds.filter((s) => s.starter), tables = new Map();
  for (const id of sizes.keys()) tables.set(id, await read(`site/tables/${id.toString(16).padStart(8, "0")}`));
  const pieces = await Promise.all(sounds.map((s) => read(`site/sounds/${s.id.replaceAll("/", ".")}`)));
  expect(Buffer.compare(compose(lib.engine.layout, pieces, tables, own), made)).toBe(0);
  expect(measure(sounds.map((s) => ({ size: s.bytes, tables: s.tables })), sizes, own).bytes).toBe(made.length);
});
test("no bank, a cut one and another format are none; a missing wavetable is an error; an empty bank is one", () => {
  for (const b of [new Uint8Array(), made.slice(0, 10), made.slice(0, -4), Uint8Array.from(made, (x, i) => (i ? x : 1))]) expect(parse(b)).toBeNull();
  expect(() => compose(bank.layout, bank.sounds.map((s) => s.bytes), new Map(), own)).toThrow();
  expect(parse(compose(bank.layout, [], new Map(), own)).sounds).toEqual([]);
});
