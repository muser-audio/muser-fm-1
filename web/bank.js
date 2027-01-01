// A bank (engine/msbank_format.h) taken apart into its sounds and wavetables, and put together from them; tools/mkbank.c makes the same bytes.
const MAGIC = 0x344b4e42, BEFORE = [0x324b4e42, 0x334b4e42], HEAD = 20, NO_TABLES = 4;
export const MAX_SOUNDS = 128;
const view = (b) => new DataView(b.buffer, b.byteOffset, b.byteLength);
const text = (b, at, room) => {
  const end = b.subarray(at, at + room).indexOf(0);
  return new TextDecoder().decode(b.subarray(at, at + (end < 0 ? room : end)));
};

export function soundOf(bytes) {
  const v = view(bytes), tables = [];
  for (let k = 0; k < NO_TABLES; k++) {
    const id = v.getUint32(8 + 4 * k, true);
    if (id && !tables.includes(id)) tables.push(id);
  }
  return { id: text(bytes, 24, 40), name: text(bytes, 64, 24), tables, bytes };
}

// -> { layout, sounds, tables: Map(id -> bytes) }, or null when it is no bank of this format
export function parse(bank) {
  if (bank.length < HEAD) return null;
  const v = view(bank), u = (at) => v.getUint32(at, true);
  const n = u(12), t = u(16);
  if ((u(0) !== MAGIC && !BEFORE.includes(u(0))) || u(8) !== bank.length || n > MAX_SOUNDS || HEAD + 4 * (n + t) > bank.length) return null;
  const pieces = [];
  for (let i = 0; i < n + t; i++) {
    const at = u(HEAD + 4 * i);
    if (at + 24 > bank.length || at + u(at) > bank.length || u(at) < 20) return null;
    pieces.push(bank.slice(at, at + u(at)));
  }
  return { layout: u(4), sounds: pieces.slice(0, n).map(soundOf), tables: new Map(pieces.slice(n).map((b) => [view(b).getUint32(4, true), b])) };
}

// what a bank of these takes: sounds [{ size, tables }], sizes: Map(wavetable -> bytes), own: the wavetables in the engine
export function measure(sounds, sizes, own) {
  const tables = [...new Set(sounds.flatMap((s) => s.tables))].filter((id) => !own.has(id));
  const forSounds = sounds.reduce((sum, s) => sum + s.size, 0), forTables = tables.reduce((sum, id) => sum + sizes.get(id), 0);
  return { tables, forSounds, forTables, bytes: HEAD + 4 * (sounds.length + tables.length) + forSounds + forTables };
}

// sounds: their bytes in order; tables: Map(id -> bytes), at least those the engine does not have
export function compose(layout, sounds, tables, own) {
  const all = sounds.map(soundOf), need = [...new Set(all.flatMap((s) => s.tables))].filter((id) => !own.has(id));
  const pieces = [...sounds, ...need.map((id) => {
    if (!tables.has(id)) throw new Error(`wavetable ${id.toString(16)} is missing`);
    return tables.get(id);
  })];
  let at = HEAD + 4 * pieces.length;
  const out = new Uint8Array(pieces.reduce((sum, p) => sum + p.length, at)), v = view(out);
  [MAGIC, layout, out.length, sounds.length, need.length].forEach((x, i) => v.setUint32(4 * i, x, true));
  pieces.forEach((p, i) => {
    v.setUint32(HEAD + 4 * i, at, true);
    out.set(p, at);
    at += p.length;
  });
  return out;
}
