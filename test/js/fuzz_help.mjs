// For test/js/fuzz.test.mjs: broken input that is made up, but the same at every run (as test/support/fuzz.h):
//
//   FUZZ_ROUNDS=100   a hundred times as many rounds (1: as many as in the normal test run)
//   FUZZ_SEED=7       other input
//   FUZZ_READER=...   only this reader, and
//   FUZZ_ONLY=1234    only this round, as a failure names them
//   FUZZ_SAVE=<file>  where the input of a failure goes, all of it

import { writeFileSync, writeSync } from 'node:fs';
import { Worker } from 'node:worker_threads';

const setting = (name, otherwise) => (process.env[name] ? Number(process.env[name]) : otherwise);
const ROUNDS = Math.max(1, setting('FUZZ_ROUNDS', 1));
const SEED = setting('FUZZ_SEED', 1);
const ONLY = setting('FUZZ_ONLY', null);
const READER = process.env.FUZZ_READER || '';

/** Random numbers that go by the seed alone. */
export function random(seed) {
  let s = seed >>> 0;
  const next = () => {  // mulberry32
    s = (s + 0x6d2b79f5) >>> 0;
    let t = s;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return (t ^ (t >>> 14)) >>> 0;
  };
  const below = (n) => (n > 0 ? next() % n : 0);
  return { next, below, oneIn: (n) => below(n) === 0, of: (list) => list[below(list.length)], between: (a, b) => a + below(b - a + 1) };
}

function hash(...parts) {
  let h = 2166136261;
  for (const c of parts.join('|')) h = Math.imul(h ^ c.charCodeAt(0), 16777619);
  return h >>> 0;
}

// Says so when a reader does not come back: nothing else can, while it is busy.
const state = new SharedArrayBuffer(4 * 1024);
const steps = new Int32Array(state, 0, 1);
const about = new Uint8Array(state, 4);
let watchdog = null;
function watch() {
  if (watchdog) return;
  watchdog = new Worker(`
    const { workerData } = require('node:worker_threads');
    const steps = new Int32Array(workerData, 0, 1), about = new Uint8Array(workerData, 4);
    let last = 0, same = 0;
    setInterval(() => {
      const now = Atomics.load(steps, 0);
      same = now === last && now % 2 === 1 ? same + 1 : 0;
      last = now;
      if (same < 20) return;
      const text = Buffer.from(about.slice()).toString('utf8').split('\\0')[0];
      require('node:fs').writeSync(1, '\\n' + text + ': does not come back\\n');
      process.kill(process.pid, 'SIGKILL');
    }, 1000);`, { eval: true, workerData: state });
  watchdog.unref();
}

const shown = (input) => {
  const text = input instanceof Uint8Array ? `bytes ${Buffer.from(input).toString('hex')}` : JSON.stringify(input);
  return text.length > 3000 ? `${text.slice(0, 3000)}... (${text.length})` : text;
};

/**
 * Runs `each(r, given)` for so many rounds; `r` is random(), and `given(input)` says what the reader gets now. `most`: how many
 * milliseconds one input may take.
 */
export async function fuzz(reader, rounds, each, { most = 1500 } = {}) {
  if (READER && READER !== reader) return;
  watch();
  let inputs = 0;
  let slowest = 0;
  const from = ONLY ?? 0;
  const to = ONLY === null ? rounds * ROUNDS : ONLY + 1;
  for (let round = from; round < to; round++) {
    let input = '';
    let since = performance.now();
    const place = `${reader}, round ${round} (FUZZ_SEED=${SEED} FUZZ_ONLY=${round})`;
    about.fill(0);
    new TextEncoder().encodeInto(place, about);
    if (steps[0] % 2 === 0) Atomics.add(steps, 0, 1);
    const took = () => {
      const ms = performance.now() - since;
      slowest = Math.max(slowest, ms);
      if (ms > most) throw new Error(`took ${Math.round(ms)} ms`);
    };
    const given = (what) => {
      if (inputs++) took();
      input = what;
      since = performance.now();
      Atomics.add(steps, 0, 2);
      return what;
    };
    try {
      await each(random(hash(SEED, reader, round)), given);
      took();
    } catch (e) {
      if (process.env.FUZZ_SAVE) writeFileSync(process.env.FUZZ_SAVE, typeof input === 'string' || input instanceof Uint8Array ? input : JSON.stringify(input));
      throw new Error(`${place}: ${e?.stack ?? e}\nwith ${shown(input)}`);
    }
  }
  Atomics.add(steps, 0, 1);
  if (process.env.FUZZ_ROUNDS) writeSync(1, `${reader}: ${inputs} inputs, at most ${Math.round(slowest)} ms\n`);
}

/** What `read` gives, or null when it refuses the input: with a message for a person, not by falling over it. */
export function orRefuses(read) {
  try {
    return read();
  } catch (e) {
    if (e?.constructor === Error && e.message) return null;
    throw e;
  }
}

// ---- making something broken of something good -------------------------------------------------

/** Changes some bytes, or takes out, doubles, moves or cuts off a piece. */
export function damage(r, bytes) {
  let b = Uint8Array.from(bytes);
  const join = (...parts) => Uint8Array.from(Buffer.concat(parts));
  for (let n = r.between(1, r.oneIn(4) ? 12 : 3); n > 0; n--) {
    const at = r.below(b.length);
    const size = Math.min(b.length - at, r.oneIn(4) ? r.below(b.length) : 1 + r.below(16));
    switch (r.below(8)) {
      case 0: b[at] ^= 1 << r.below(8); break;
      case 1: b[at] = r.next(); break;
      case 2: b[at] = r.of([0, 0xff, 0x7f, 0x80, 1]); break;
      case 3: b = b.slice(0, at); break;
      case 4: b = join(b.subarray(0, at), b.subarray(at + size)); break;
      case 5: { const to = r.below(b.length + 1); b = join(b.subarray(0, to), b.subarray(at, at + size), b.subarray(to)); break; }
      case 6: b = join(b.subarray(0, at), new Uint8Array(1 + r.below(8)).fill(r.next()), b.subarray(at)); break;
      default: b.fill(r.oneIn(2) ? 0xff : 0, at, at + (r.oneIn(2) ? 2 : 4)); break;
    }
  }
  return b;
}

export const damageText = (r, text) => Buffer.from(damage(r, Buffer.from(text))).toString(r.oneIn(4) ? 'latin1' : 'utf8');

/** Bytes that mean nothing. */
export const noise = (r, most) => Uint8Array.from({ length: r.below(most + 1) }, () => r.next());

const ODD = [
  null, true, false, 0, -1, 1, 0.5, 2, 7, 8, 32, 33, 64, 100, 255, 256, 1000, 2048, 65535, 65536, 2 ** 31, -(2 ** 31), 2 ** 32, 2 ** 53, 1e9, 1e10, 1e30, -1e30, 3.4e38, 3.5e38, 1e300, 1e308, 1e-45, 1e-300,
  '', 'a', '0', '-1', 'rpm', 'diff1', 'g_lat', '768:RPM', 'x1:a', 'custom', '\u0000', 'a\u0000b', '\ud800', '😀', '#GGGGGG', '#12345', '__proto__', 'constructor', 'toString', '<img src=x onerror=alert(1)>', '=1+1',
  [], {}, [[]], [null], [1, 2, 3], [{}], { a: 1 }, { length: 5 },
];
const NAMES = ODD.filter((v) => typeof v === 'string');
export const odd = (r) => {
  if (r.oneIn(25)) return 'x'.repeat(1 + r.below(3000));
  if (r.oneIn(40)) return Array.from({ length: r.below(200) }).reduce((inner) => [inner], 1);
  return structuredClone(r.of(ODD));
};

// Every place in a JSON value: { of, key }.
function places(v, out = []) {
  if (v && typeof v === 'object') {
    for (const key of Object.keys(v)) {
      out.push({ of: v, key });
      places(v[key], out);
    }
  }
  return out;
}

/** Changes a value of JSON where it counts: another value, one from elsewhere, one that is gone, many of it, another key. */
export function damageValue(r, good) {
  const v = structuredClone(good);
  for (let n = r.between(1, r.oneIn(5) ? 8 : 3); n > 0; n--) {
    const all = places(v);
    if (!all.length) break;
    const { of: at, key } = r.of(all);
    const other = r.of(all);
    switch (r.below(8)) {
      case 0: case 1: case 2: at[key] = odd(r); break;
      case 3: at[key] = structuredClone(other.of[other.key]); break;
      case 4: if (Array.isArray(at)) at.splice(Number(key), 1); else delete at[key]; break;
      case 5: if (Array.isArray(at)) at.splice(Number(key), 0, structuredClone(at[key])); break;
      case 6: if (Array.isArray(at)) for (let i = r.below(r.oneIn(10) ? 500 : 30); i > 0; i--) at.push(structuredClone(at[key])); break;
      default:
        if (!Array.isArray(at)) {
          const value = at[key];
          delete at[key];
          Object.defineProperty(at, r.oneIn(2) ? other.key : r.of(NAMES), { value, enumerable: true, configurable: true, writable: true });
        }
        break;
    }
    if (JSON.stringify(v).length > 300000) break;
  }
  return v;
}

/** The same as text, now and then with what JSON.parse() knows and JSON.stringify() does not write. */
export function damageJson(r, good) {
  if (r.oneIn(25)) return Buffer.from(noise(r, 200)).toString('latin1');
  let text = JSON.stringify(damageValue(r, good));
  if (r.oneIn(6)) text = text.replace(/\d+/g, (d) => (r.oneIn(12) ? r.of(['1e999', '-1e999', '1e-999', '-0', '00', '0x1']) : d));
  if (r.oneIn(12)) text = damageText(r, text);
  return text;
}
