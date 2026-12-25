// A log as a file: reads one, also one that someone else gave, and writes one (the mock server and the tests), as
// lib/dashcore/src/dashcore/log_format.h. The format is in docs/profile-schema.md, "Log file". A file from elsewhere
// can hold anything: every size, number and text is checked, and what does not make sense is left out or refused.

export const LOG_VERSION = 1;
export const MAX_LOG_VALUES = 24;
export const MAX_LOG_BYTES = 32 * 1024 * 1024;  // the dashboard has 9.9 MB for everything
const MOST_LOOKED = 64 * 1024 * 1024;
export const LOG_KINDS = ['automatic', 'recorded', 'saved'];
export const LOG_RATE = { min: 1, max: 20 };

const START = [0x4d, 0x58, 0x4c, 0x4f, 0x47, 0x0d, 0x0a, 0x00];  // "MXLOG\r\n" and a 0
const SYNC = [0x4c, 0x47];
const BLOCK = { info: 0, head: 1, samples: 2, mark: 3, gap: 4 };
const MARK_KINDS = ['hand', 'alarm', 'note'];
const MOST_TEXT = 256;       // bytes of a name in it
const MOST_SAMPLES = 4e6;    // of all files that the dashboard can hold
// Values x samples, each a number in memory (192 MB): a drive of almost 14 hours with 24 values, 20 times a second. The largest log
// of a real drive is not half of that; a file made for it asked for 6 GB, as a value that stands still costs next to nothing.
export const MOST_LOG_NUMBERS = 24e6;
const MOST_MS = 2 ** 32;

const CRC = Uint32Array.from({ length: 256 }, (_, n) => {
  let c = n;
  for (let i = 0; i < 8; i++) c = (c >>> 1) ^ (c & 1 ? 0xedb88320 : 0);
  return c >>> 0;
});
function crc32(bytes, from, to) {
  let c = 0xffffffff;
  for (let i = from; i < to; i++) c = CRC[(c ^ bytes[i]) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}

class Broken extends Error {}

// The bytes of one block. Reading past the end is an error, never something made up.
class Reader {
  constructor(bytes, from, to) {
    Object.assign(this, { bytes, at: from, to });
  }
  get left() { return this.to - this.at; }
  u8() {
    if (this.at >= this.to) throw new Broken();
    return this.bytes[this.at++];
  }
  u16() { return this.u8() + this.u8() * 256; }
  // Not with shifts: those are of 32 bits.
  number() {
    let v = 0;
    for (let i = 0, by = 1; i < 8; i++, by *= 128) {
      const b = this.u8();
      v += (b & 0x7f) * by;
      if (b < 0x80) return v;
    }
    throw new Broken();
  }
  difference() {
    const v = this.number();
    return v % 2 ? -(v + 1) / 2 : v / 2;
  }
  text() {
    const n = this.number();
    if (n > MOST_TEXT || n > this.left) throw new Broken();
    this.at += n;
    return new TextDecoder().decode(this.bytes.subarray(this.at - n, this.at)).replace(/[\u0000-\u001f\u007f-\u009f\u2028-\u202e\u2066-\u2069]/g, ' ');
  }
}

// Goes through the blocks, past what is damaged: `each(type, reader, check)`. Returns how many bytes were in none.
// Looking for a block in bytes that only seem to have one takes long: a file that was made to do that is given up.
function eachBlock(bytes, from, each) {
  let lost = 0;
  let at = from;
  let looked = 0;
  while (at < bytes.length) {
    const size = at + 9 <= bytes.length ? bytes[at + 3] + bytes[at + 4] * 256 + 9 : Infinity;
    const end = at + size;
    const seems = bytes[at] === SYNC[0] && bytes[at + 1] === SYNC[1] && end <= bytes.length;
    if (!seems || new DataView(bytes.buffer, bytes.byteOffset + end - 4, 4).getUint32(0, true) !== crc32(bytes, at + 2, end - 4)) {
      if (seems) looked += size;
      if (looked > MOST_LOOKED) return lost + bytes.length - at;
      at++;
      lost++;
      continue;
    }
    each(bytes[at + 2], new Reader(bytes, at + 5, end - 4), bytes[end - 4]);
    at = end;
  }
  return lost;
}

const TOO_NEW = 'This log was made by a newer version. Update the dashboard first.';

/**
 * Reads a log file. Throws an English message when it is none, or a newer one. Returns
 *  - `info`: { id, kind, from, to, firmware }: which log it was; times in ms since the dashboard started;
 *  - `values`: [{ key, label, unit, decimals, data }], `data` a Float64Array with one number per time, NaN where it was not there;
 *  - `times`: a Float64Array, in ms, rising; `everyMs`: about how far apart; `profile`: the name of the profile;
 *  - `marks`: [{ ms, kind: 'hand', 'alarm' or 'note', text }]; `gaps`: [{ from, to }]: what the dashboard could not keep up with;
 *  - `damaged`: a part could not be read.
 */
export function readLog(bytes) {
  if (bytes.length > MAX_LOG_BYTES) throw new Error('This file is too large to be a log.');
  if (bytes.length < START.length || START.some((b, i) => bytes[i] !== b)) throw new Error('This is not a log of a dashboard.');
  const info = { id: 0, kind: 'automatic', from: 0, to: MOST_MS, firmware: '' };
  const columns = [];      // { key, label, unit, decimals, by, data }; `data` has room for `room` samples
  const byKey = new Map();
  const times = [];
  let room = 1024;
  const marks = [];
  const gaps = [];
  let head = null;
  let profile = '';
  let everyMs = 0;
  let broken = 0;
  let newer = false;

  function notTooMuch(samples) {
    if (samples * columns.length > MOST_LOG_NUMBERS) throw new Error(`This log is too large to open: ${columns.length} values, more than ${times.length} times each.`);
  }
  const more = (data = []) => {
    const out = new Float64Array(room).fill(NaN);
    out.set(data);
    return out;
  };

  function readHead(r, check) {
    head = null;
    if (r.u8() > LOG_VERSION) { newer = true; return; }
    const every = r.u16();
    const name = r.text();
    const n = r.number();
    if (every < 1 || n > MAX_LOG_VALUES) throw new Broken();
    const values = [];
    for (let i = 0; i < n; i++) {
      const v = { key: r.text(), label: r.text(), unit: r.text(), decimals: r.u8() };
      if (v.decimals > 6) throw new Broken();
      values.push(v);
    }
    // The same value in another unit or with another name is another column.
    head = {
      check, everyMs: every,
      columns: values.map((v) => {
        const id = JSON.stringify([v.key, v.unit, v.decimals]);
        if (!byKey.has(id)) {
          if (columns.length >= 8 * MAX_LOG_VALUES) throw new Broken();
          byKey.set(id, columns.push({ ...v, by: 10 ** v.decimals, data: null }) - 1);
          notTooMuch(times.length);
          columns.at(-1).data = more();
        }
        return columns[byKey.get(id)];
      }),
    };
    if (new Set(head.columns).size !== head.columns.length) { head = null; throw new Broken(); }
    profile = name;
    everyMs = everyMs ? Math.min(everyMs, every) : every;
  }

  function readSamples(r) {
    const check = r.u8();
    const first = r.number();
    r.number();  // how long it is: for the dashboard
    if (!head || head.check !== check || first >= MOST_MS) throw new Broken();
    const n = head.columns.length;
    const last = new Array(n).fill(0);
    let ms = first;
    for (let start = true; r.left > 0; start = false) {
      if (!start) ms += r.difference() + head.everyMs;
      const mask = Array.from({ length: Math.ceil(n / 8) }, () => r.u8());
      for (let i = 0; i < n; i++) if (mask[i >> 3] & (1 << (i & 7))) last[i] += r.difference();
      // Only forwards, and only what this log is of.
      if (!(ms >= 0 && ms < MOST_MS) || (times.length && ms <= times[times.length - 1])) continue;
      if (ms < info.from || ms > info.to) continue;
      if (times.length >= MOST_SAMPLES) throw new Broken();
      notTooMuch(times.length + 1);
      const at = times.push(ms) - 1;
      if (at >= room) {
        room = Math.min(Math.ceil(room * 1.5), Math.floor(MOST_LOG_NUMBERS / columns.length));
        for (const c of columns) c.data = more(c.data);
      }
      for (let i = 0; i < n; i++) if (last[i] !== 0) head.columns[i].data[at] = (last[i] > 0 ? last[i] - 1 : last[i]) / head.columns[i].by;
    }
  }

  const inside = (ms) => ms >= info.from && ms <= info.to;
  const read = {
    [BLOCK.info]: (r) => {
      if (r.u8() > LOG_VERSION) { newer = true; return; }
      info.id = r.number();
      info.kind = LOG_KINDS[r.u8()] || LOG_KINDS[0];
      info.from = r.number();
      info.to = r.number() || MOST_MS;
      info.firmware = r.text();
    },
    [BLOCK.head]: readHead,
    [BLOCK.samples]: readSamples,
    [BLOCK.mark]: (r) => {
      const m = { ms: r.number(), kind: MARK_KINDS[r.u8()] || MARK_KINDS[0], text: r.text() };
      if (inside(m.ms) && marks.length < 10000) marks.push(m);
    },
    [BLOCK.gap]: (r) => {
      const from = r.number();
      const to = from + r.number();
      if (to > info.from && from < info.to && gaps.length < 10000) gaps.push({ from: Math.max(from, info.from), to: Math.min(to, info.to) });
    },
  };
  let blocks = 0;
  const lost = eachBlock(bytes, START.length, (type, r, check) => {
    blocks++;
    try {
      read[type]?.(r, check);  // one that this version does not know: something that was added
    } catch (e) {
      if (!(e instanceof Broken)) throw e;
      broken++;
    }
  });
  if (newer) throw new Error(TOO_NEW);
  if (!blocks) throw new Error('This log is damaged: nothing in it can be read.');
  marks.sort((a, b) => a.ms - b.ms);
  return {
    info: { ...info, from: times[0] ?? info.from, to: times.at(-1) ?? info.from }, profile, everyMs: everyMs || 100,
    times: Float64Array.from(times), values: columns.map(({ by, data, ...v }) => ({ ...v, data: data.subarray(0, times.length) })), marks, gaps, damaged: lost > 0 || broken > 0,
  };
}

// ---- writing one -----------------------------------------------------------------------------

class Writer {
  constructor() { this.out = []; }
  u8(v) { this.out.push(v & 0xff); }
  u16(v) { this.out.push(v & 0xff, (v >> 8) & 0xff); }
  number(v) {
    for (let n = v; ; n = Math.floor(n / 128)) {
      if (n < 128) { this.out.push(n); return; }
      this.out.push((n % 128) | 0x80);
    }
  }
  difference(v) { this.number(v < 0 ? -v * 2 - 1 : v * 2); }
  text(s) {
    const bytes = new TextEncoder().encode(s);
    let n = Math.min(bytes.length, MOST_TEXT);
    while (n < bytes.length && (bytes[n] & 0xc0) === 0x80) n--;  // never half a character
    this.number(n);
    this.out.push(...bytes.subarray(0, n));
  }
}

const roundAway = (v) => Math.sign(v) * Math.round(Math.abs(v));

function codeOf(v, decimals) {
  if (v === null || v === undefined || !Number.isFinite(Math.fround(v))) return 0;
  const q = roundAway(Math.max(-1e12, Math.min(1e12, Math.fround(v) * 10 ** decimals)));
  return q >= 0 ? q + 1 : q;
}

function blockOf(type, fill) {
  const w = new Writer();
  fill(w);
  const body = Uint8Array.from([type, w.out.length & 0xff, w.out.length >> 8, ...w.out]);
  const crc = crc32(body, 0, body.length);
  return [...SYNC, ...body, crc & 0xff, (crc >>> 8) & 0xff, (crc >>> 16) & 0xff, crc >>> 24];
}

/** What a file starts with: { id, kind, from, to, firmware }, as readLog() gives them. */
export function logFileStart({ id, kind, from, to, firmware = '' }) {
  return Uint8Array.from([...START, ...blockOf(BLOCK.info, (w) => {
    w.u8(LOG_VERSION);
    w.number(id);
    w.u8(Math.max(0, LOG_KINDS.indexOf(kind)));
    w.number(from);
    w.number(to);
    w.text(firmware);
  })]);
}

/** Writes the blocks of a drive, as dash::LogEncoder does: take() gives those so far. */
export function logEncoder() {
  let out = [];
  let samples = null;  // a Writer, while there are any
  let last = [];
  let decimals = [];
  let everyMs = 100;
  let check = 0;
  let firstMs = 0;
  let lastMs = 0;

  function endSamples() {
    if (!samples) return;
    const { out: body } = samples;
    samples = null;
    out.push(...blockOf(BLOCK.samples, (w) => {
      w.u8(check);
      w.number(firstMs);
      w.number(lastMs - firstMs);
      for (const b of body) w.out.push(b);
    }));
  }
  return {
    head(h) {
      endSamples();
      out.push(...blockOf(BLOCK.head, (w) => {
        w.u8(LOG_VERSION);
        w.u16(h.everyMs);
        w.text(h.profile || '');
        w.number(h.values.length);
        for (const v of h.values) {
          w.text(v.key);
          w.text(v.label);
          w.text(v.unit);
          w.u8(v.decimals);
        }
      }));
      check = out[out.length - 4];
      decimals = h.values.map((v) => v.decimals);
      everyMs = h.everyMs;
    },
    sample(ms, values) {
      if (samples && samples.out.length >= 0xf000) endSamples();
      if (!samples) {
        samples = new Writer();
        firstMs = ms;
        last = decimals.map(() => 0);
      } else {
        samples.difference(ms - lastMs - everyMs);
      }
      lastMs = ms;
      const mask = samples.out.length;
      for (let i = 0; i < Math.ceil(decimals.length / 8); i++) samples.u8(0);
      decimals.forEach((d, i) => {
        const code = codeOf(values[i], d);
        if (code === last[i]) return;
        samples.out[mask + (i >> 3)] |= 1 << (i & 7);
        samples.difference(code - last[i]);
        last[i] = code;
      });
    },
    mark({ ms, kind, text }) {
      out.push(...blockOf(BLOCK.mark, (w) => { w.number(ms); w.u8(MARK_KINDS.indexOf(kind)); w.text(text); }));
    },
    gap(from, to) {
      out.push(...blockOf(BLOCK.gap, (w) => { w.number(from); w.number(to - from); }));
    },
    size: () => out.length + (samples ? samples.out.length : 0),
    take() {
      endSamples();
      const bytes = Uint8Array.from(out);
      out = [];
      return bytes;
    },
  };
}
