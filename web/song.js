// A loop kept in the FM-1 (engine/mssong.h) read, and made into a standard MIDI file: a track for each sound, the notes where the FM-1 plays them.
const MAGIC = 0x31474e53, BEAT = 96, GRID = [1, 48, 32, 24, 16, 12], HEAD = 124, KEPT = 28;

export function idOf(text) {                   // FNV-1a, as the FM-1 knows a sound
  let h = 2166136261;
  for (const b of new TextEncoder().encode(text)) h = Math.imul(h ^ b, 16777619) >>> 0;
  return h || 1;
}
// -> { bars, tempo, sounds: [{ id, notes: [{ at, length, key, velocity }] }] }, or null when it is no loop
export function parseSong(bytes) {
  const v = new DataView(bytes.buffer, bytes.byteOffset, bytes.length);
  if (bytes.length < HEAD || v.getUint32(0, true) !== MAGIC) return null;
  const length = v.getUint16(4, true), n = v.getUint16(6, true), g = GRID[bytes[9] & 7];
  if (!length || !n || !g || !bytes[8] || bytes.length !== HEAD + 8 * n) return null;
  const sounds = [0, 1, 2, 3].map((i) => ({ id: v.getUint32(12 + KEPT * i, true), notes: [] }));
  for (let at = HEAD; at < bytes.length; at += 8) {
    if (bytes[at + 7] > 3) return null;
    sounds[bytes[at + 7]].notes.push({ at: Math.floor((v.getUint16(at, true) + (g >> 1)) / g) * g % length, length: v.getUint16(at + 2, true), key: bytes[at + 4], velocity: bytes[at + 5] });
  }
  return { bars: length / (4 * BEAT), tempo: bytes[8], sounds: sounds.filter((s) => s.notes.length) };
}
const number = (x) => { const b = [x & 127]; while ((x >>= 7)) b.unshift(x & 127 | 128); return b; };
const long = (x) => [x >>> 24, x >>> 16 & 255, x >>> 8 & 255, x & 255];
const word = (text) => { const b = [...new TextEncoder().encode(text)]; return [...number(b.length), ...b]; };
function track(events, end) {                  // [[tick, bytes]], an end before a beginning
  let was = 0;
  const body = [...events.sort((a, b) => a[0] - b[0]), [end, [0xff, 0x2f, 0]]].flatMap(([at, b]) => { const d = number(at - was); was = at; return [...d, ...b]; });
  return [0x4d, 0x54, 0x72, 0x6b, ...long(body.length), ...body];
}
// what: for each of song.sounds { name, drums }; drums go to channel 10
export function toMidi(song, what, title) {
  const end = song.bars * 4 * BEAT, us = Math.round(6e7 / song.tempo);
  let free = 0;
  const tracks = song.sounds.map((s, i) => {
    const ch = what[i].drums ? 9 : free++, offs = [], ons = [];
    for (const key of new Set(s.notes.map((x) => x.key))) {
      const same = s.notes.filter((x) => x.key === key).sort((a, b) => a.at - b.at || b.velocity - a.velocity).filter((x, k, all) => !k || x.at !== all[k - 1].at);
      same.forEach((x, k) => {                 // until it is struck again, or the loop is over
        ons.push([x.at, [0x90 | ch, key, x.velocity]]);
        offs.push([Math.min(x.at + x.length, same[k + 1]?.at ?? end, end), [0x80 | ch, key, 0]]);
      });
    }
    return track([[0, [0xff, 3, ...word(what[i].name)]], ...offs, ...ons], end);
  });
  const first = track([[0, [0xff, 3, ...word(title)]], [0, [0xff, 0x51, 3, us >> 16, us >> 8 & 255, us & 255]], [0, [0xff, 0x58, 4, 4, 2, 24, 8]]], end);
  return new Uint8Array([0x4d, 0x54, 0x68, 0x64, 0, 0, 0, 6, 0, 1, 0, tracks.length + 1, 0, BEAT, ...first, ...tracks.flat()]);
}
