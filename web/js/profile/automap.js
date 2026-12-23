// Automatic mapping of DBC signals to logical channels (runs in the browser and in Node).
//
// A wrong mapping is worse than none: somebody then drives with a wrong oil pressure on the screen. So a
// signal is only mapped when the name, the unit, its place in the message and the CAN data leave one answer.
// With any doubt the channel stays without a signal, and `doubts` has what the user can choose from and why.
//
// Per channel:
//   1. the signals of which the name can be it (signal_names.js);
//   2. without those that cannot be it: another unit, a few bits, a range or a place in the message that cannot
//      be (rejectReason);
//   3. with CAN data: only what is on the bus, and nothing impossible as long as there is something possible;
//   4. of those, the ones with the clearest name (standing). When that is one signal, and nothing about it is
//      in doubt, it is mapped. Otherwise the user is asked.
// docs/profile-schema.md has the list of doubts.

import { frameKey } from '../dbc/can_id.js';
import { bitPositions, decodeSignal, hexToBytes } from '../dbc/decode.js';
import { CHANNELS } from './channels.js';
import { commonWords, doubtfulMessage, nameWords, readName } from './signal_names.js';
import { conversionFor, otherZero, unitConversion } from './units.js';

/** Live frames from GET /api/frames as a Map frameKey -> { bytes, dlc }. Empty: no data. */
export function framesByKey(frames) {
  const out = new Map();
  for (const f of frames || []) {
    if (!f || f.n === 0) continue;
    out.set(frameKey(f.id, f.ext), { bytes: f.bytes || hexToBytes(f.data || ''), dlc: f.dlc });
  }
  return out;
}

const INPUT_WORDS = new Set(['in', 'input', 'inputs', 'req', 'request', 'cmd', 'command', 'rx']);

/** True when a message name suggests data sent to the ECU rather than by it. */
export function looksLikeInput(messageName) {
  return nameWords(messageName).some((w) => INPUT_WORDS.has(w));
}

/**
 * Decodes a signal from a live frame, multiplexing included. Returns the physical value,
 * or null when the frame does not hold it (too short, other multiplexer value).
 */
export function decodeFromFrame(message, sig, frame) {
  if (!frame) return null;
  if (sig.mux && sig.mux.switch !== undefined && sig.mux.switch !== null) {
    const sw = message.signals.find((s) => s.name === sig.mux.switch);
    if (!sw || decodeSignal(frame.bytes, frame.dlc, sw) !== sig.mux.value) return null;
  }
  return decodeSignal(frame.bytes, frame.dlc, sig);
}

export function isPlausible(channel, value) {
  if (channel.quantity === 'bitmask') return true;
  return value >= channel.min && value <= channel.max;
}

const applyConvert = (value, convert) => (convert ? value * convert.scale + convert.offset : value);
const isNumber = (v) => v !== null && v !== undefined;

/** What a candidate of `channel` shows now, with its signal in `unit` (its own when not given); null: not known. */
export function valueIn(channel, candidate, unit = candidate.unit) {
  return candidate.read === null ? null : applyConvert(candidate.read, conversionFor(unit, channel));
}

// ---- what a signal can hold ------------------------------------------------------------------------

/** The lowest and highest value its bits can give, as [lo, hi]. */
function possibleRange(sig) {
  if (sig.type && sig.type !== 'int') return [-Infinity, Infinity];
  const raw = sig.signed ? [-(2 ** (sig.len - 1)), 2 ** (sig.len - 1) - 1] : [0, 2 ** sig.len - 1];
  return raw.map((r) => r * sig.factor + sig.offset).sort((a, b) => a - b);
}

/** The range the DBC gives, or null: also when it only says what the bits can hold, scaled or not. */
function givenRange(sig) {
  if (!isNumber(sig.min) || !isNumber(sig.max)) return null;
  const near = (a, b) => Math.abs(a - b) <= 0.01 * Math.max(1, Math.abs(b));
  const [lo, hi] = possibleRange(sig);
  const raw = 2 ** (sig.signed ? sig.len - 1 : sig.len) - 1;
  return (near(sig.min, lo) && near(sig.max, hi)) || near(sig.max, raw) ? null : [sig.min, sig.max];
}

// Why a signal cannot be this channel, or '' if it can.
function rejectReason(channel, m, sig) {
  if (sig.len === 1) return 'a single bit';
  if (sig.len < (channel.minBits ?? 6)) return `only ${sig.len} bits, so a switch or a state`;
  const unit = unitConversion(sig.unit, channel.quantity);
  if (!unit.ok) return `its unit "${sig.unit}" is not a ${channel.quantity === 'vehicleSpeed' ? 'speed' : channel.quantity}`;
  if (channel.quantity === 'bitmask' && (sig.factor !== 1 || sig.offset !== 0 || (sig.type && sig.type !== 'int'))) {
    return 'a bit mask has no scaling';
  }
  if (sig.factor === 0) return 'its factor is 0, so it always has the same value';
  if (m.dlc > 8) return `its message has ${m.dlc} bytes (CAN FD), which the dashboard does not receive`;
  if (!bitPositions(sig)) return 'it runs past the end of a CAN message (8 bytes)';
  const by = sig.mux?.switch && m.signals.find((s) => s.name === sig.mux.switch);
  if (by?.mux && by.mux.role !== 'multiplexor') return 'it depends on two switches in its message, and the dashboard can only follow one';
  if (isNumber(sig.min) && isNumber(sig.max)) {
    const ends = [sig.min, sig.max].map((v) => v * unit.scale + unit.offset);
    if (Math.max(...ends) < channel.min || Math.min(...ends) > channel.max) {
      return `its range ${sig.min} to ${sig.max} cannot hold a plausible value`;
    }
  }
  return '';
}

// ---- doubts about the unit -------------------------------------------------------------------------

// What to choose from when the file does not tell the unit.
const UNITS_TO_CHOOSE = {
  temperature: ['°C', '°F', 'K'], pressure: ['kPa', 'bar', 'psi', 'mbar'], vehicleSpeed: ['km/h', 'mph'], voltage: ['V', 'mV'],
  percent: ['%'], angle: ['°'], speed: ['rpm'], afr: ['AFR', 'lambda'], lambda: ['lambda', 'AFR'],
};

// The units in which the signal can be the channel, given its bits and its value now (null: not known).
function possibleUnits(channel, sig, now) {
  const all = UNITS_TO_CHOOSE[channel.quantity] || [];
  const fits = all.filter((u) => {
    const c = conversionFor(u, channel);
    const [, hi] = possibleRange(sig).map((v) => applyConvert(v, c)).sort((a, b) => a - b);
    const step = Math.abs(sig.factor) * (c ? c.scale : 1);
    return hi >= channel.needs && step <= channel.needs / 4 && (now === null || isPlausible(channel, applyConvert(now, c)));
  });
  return fits.length ? fits : all;
}

// Whether a signal without a unit can only be in the channel's own one.
function unitIsClear(channel, sig, hit, facts) {
  const [lo, hi] = possibleRange(sig);
  const given = givenRange(sig);
  const step = Math.abs(sig.factor);
  switch (channel.quantity) {
    case 'speed': case 'count': case 'bitmask':
      return true;
    case 'angle':
      return hit.tier < 2;
    case 'temperature': case 'vehicleSpeed': {
      // Scaled in the same way as others of its kind, and those are all in the channel's unit.
      const same = facts.units(channel.quantity).filter((u) => u.factor === sig.factor && u.offset === sig.offset);
      return same.length > 0 && facts.units(channel.quantity).every((u) => u.own);
    }
    case 'percent':  // 0 to 100
      return given ? given[1] >= 99 && given[1] <= 105 && given[0] >= -5 : hi >= 99.5 && hi <= 100.5 && lo > -1;
    case 'voltage':
      return step >= 0.001 && step <= 0.5 && hi >= channel.needs;
    case 'afr':  // no lambda: that has smaller steps, and ends sooner
      return step >= 0.01 && (given ? given[1] : hi) >= 15;
    case 'lambda':
      return given ? given[1] < 6 : hi < 6 || step <= 0.001;
    default:
      return false;  // a pressure can be in anything
  }
}

// { why, units } when the unit is in doubt (units: what to choose from), else null.
function unitDoubt(channel, sig, hit, facts, now) {
  const unit = unitConversion(sig.unit, channel.quantity);
  if (unit.note === 'unitless') {
    const named = hit.unit && conversionFor(hit.unit, channel);
    if (named) return { why: `The file gives no unit, and its name says ${hit.unit}`, units: [hit.unit] };
    if (hit.unit || unitIsClear(channel, sig, hit, facts)) return null;
    return { why: 'The file gives no unit', units: possibleUnits(channel, sig, now) };
  }
  if (unit.note === 'unknown') {
    if (channel.quantity === 'count' || channel.quantity === 'bitmask') return null;
    return { why: `The file gives the unit "${sig.unit}", which is not clear`, units: possibleUnits(channel, sig, now) };
  }
  if (otherZero(unit, channel)) {
    return {
      why: channel.zero === 'vacuum'
        ? `Its unit "${sig.unit}" counts from the outside air, and ${channel.label} from vacuum, so 101.3 kPa is added`
        : `Its unit "${sig.unit}" counts from vacuum, and ${channel.label} from the outside air, so 101.3 kPa is taken off`,
      units: [sig.unit],
    };
  }
  // Written as "0.1 × raw - 101.3 kPa": 0 is the outside air.
  const zero = sig.offset * unit.scale;
  if (channel.zero === 'vacuum' && zero > -106 && zero < -95) {
    return { why: `It starts at ${sig.offset} ${sig.unit}, so it seems to count from the outside air, and ${channel.label} counts from vacuum: 101.3 kPa is added`, units: [`${sig.unit}(g)`] };
  }
  if (hit.unit) {
    const a = conversionFor(hit.unit, channel);
    const b = conversionFor(sig.unit, channel);
    if ((a?.scale ?? 1) !== (b?.scale ?? 1)) return { why: `Its name says ${hit.unit}, and its unit ${sig.unit}`, units: [hit.unit, sig.unit] };
  }
  return null;
}

// ---- doubts about the place in the message ---------------------------------------------------------

// The bits of a signal as two numbers of 32, to compare them quickly.
const masks = new WeakMap();
function maskOf(sig) {
  let m = masks.get(sig);
  if (!m) {
    m = [0, 0];
    for (const p of bitPositions(sig) || []) m[p >> 5] |= 1 << (p & 31);
    masks.set(sig, m);
  }
  return m;
}

const sameLayout = (a, b) => ['start', 'len', 'order', 'signed', 'type', 'factor', 'offset', 'unit'].every((f) => a[f] === b[f])
  && a.mux?.switch === b.mux?.switch && a.mux?.value === b.mux?.value;

// A signal of the message that has some of the same bits, as if one of the two is wrong. A signal of the whole
// message is no mistake, and neither is a second name for the same.
function sharesBits(m, sig) {
  const [lo, hi] = maskOf(sig);
  const page = sig.mux?.switch ? sig.mux : null;
  if (sig.mux?.switch === null) return null;
  return m.signals.find((s) => {
    if (s === sig || s.len >= 2 * sig.len || s.mux?.switch === null) return false;
    const [a, b] = maskOf(s);
    if (!(a & lo) && !(b & hi)) return false;
    if (page && s.mux?.switch && (s.mux.switch !== page.switch || s.mux.value !== page.value)) return false;
    return !sameLayout(s, sig);
  });
}

function placeDoubt(m, sig, facts) {
  if (facts.sameId(m) > 1) return 'The file has two messages with this identifier';
  if (facts.isLoose(m, sig)) return 'It may be of another message: the file has an empty line above it, as if a line is gone';
  if (m.signals.filter((s) => s.name === sig.name).length > 1) {
    return 'Its message has two signals with this name, and the dashboard can only use the first';
  }
  if (Math.max(...bitPositions(sig)) >= m.dlc * 8) return `It runs past the end of its message, which has ${m.dlc} bytes`;
  if (sig.mux?.switch === null) return 'It is only in some of the messages, and the file does not say in which, so its value may jump';
  const other = sharesBits(m, sig);
  if (other) return `It has bits that "${other.name}" has too, so one of them is wrong in the file`;
  if (sig.len === 32 && (sig.type || 'int') === 'int' && sig.factor === 1 && sig.offset === 0) {
    return 'It has 32 bits without a scale: often that is a number with decimals (a float), and the file does not say so';
  }
  return '';
}

function valueDoubt(channel, sig, convert) {
  if (channel.id === 'gear' && sig.values) {
    const wrong = Object.entries(sig.values).find(([raw, text]) => {
      const n = /\d+/.exec(text);
      const gear = Number(raw) * sig.factor + sig.offset;
      return n ? Number(n[0]) !== gear : gear >= 1 && gear <= 6 && /^\s*(?:p|r|n|d|park|rev|reverse|neutral|drive)\b/i.test(text);
    });
    if (wrong) return `Its value ${Number(wrong[0])} means "${wrong[1].slice(0, 20)}", so it is not the number of the gear`;
  }
  const own = (v) => applyConvert(v, convert);
  const hi = Math.max(...possibleRange(sig).map(own));
  if (hi < channel.needs) return `It can be ${Number(hi.toPrecision(3))}${channel.unit && ` ${channel.unit}`} at most`;
  const given = givenRange(sig);
  if (given && channel.most && own(given[1]) > channel.most) return `Its range goes to ${given[1]} ${sig.unit}, far more than ${channel.label} has`;
  return '';
}

// ---- candidates ------------------------------------------------------------------------------------

const MOST_SIGNALS = 50;  // of one channel: more are only in a file made to keep the browser busy

/** What is needed of the whole file, once: which signals can be which channel, and what the units and
 * identifiers in it are. */
function readLayer(signalsLayer) {
  const messages = signalsLayer.messages || [];
  const hits = new Map(CHANNELS.map((c) => [c.id, []]));
  const ids = new Map();
  const units = {};
  const names = messages.flatMap((m) => m.signals.map((s) => s.name));
  const common = commonWords(names);
  const seen = new Set();
  for (const m of messages) {
    const key = frameKey(m.id, m.ext);
    ids.set(key, (ids.get(key) || 0) + 1);
    const message = new Set(nameWords(m.name));
    m.signals.forEach((sig, index) => {
      const ref = `${key}:${sig.name}`;
      if (seen.has(ref)) return;  // the dashboard uses the first of the name
      seen.add(ref);
      for (const hit of readName(sig.name, common, message)) {
        const list = hits.get(hit.channel.id);
        if (list.length < MOST_SIGNALS) list.push({ m, sig, index, hit });
      }
      for (const quantity of ['temperature', 'vehicleSpeed']) {
        const u = unitConversion(sig.unit, quantity);
        if (!u.ok || (u.note !== '' && u.note !== 'converted')) continue;
        (units[quantity] ||= []).push({ factor: sig.factor, offset: sig.offset, own: u.note === '' });
      }
    });
  }
  const apart = new Set((signalsLayer.loose || []).map((l) => `${frameKey(l.msg, l.ext)}:${l.signal}`));
  // The first line that could not be read, per channel that its signal can be.
  const lost = new Map();
  for (const l of signalsLayer.lost || []) {
    for (const hit of readName(l.name, common)) if (!hit.doubt && !lost.has(hit.channel.id)) lost.set(hit.channel.id, l);
  }
  return {
    hits, lost, units: (quantity) => units[quantity] || [], sameId: (m) => ids.get(frameKey(m.id, m.ext)),
    isLoose: (m, sig) => apart.has(`${frameKey(m.id, m.ext)}:${sig.name}`),
  };
}

function makeCandidate(channel, { m, sig, index, hit }, facts, live) {
  const c = {
    msg: m.id, ext: !!m.ext, msgName: m.name, signal: sig.name, unit: sig.unit || '', convert: conversionFor(sig.unit, channel),
    note: unitConversion(sig.unit, channel.quantity).note, rank: hit.tier, index,
    muxed: !!(sig.mux && sig.mux.switch), input: looksLikeInput(m.name),
    received: null, read: null, value: null, plausible: null, units: null, sig,
    byName: '', reasons: [],
  };
  if (live && live.size) {
    const frame = live.get(frameKey(m.id, m.ext));
    c.received = !!frame;
    const v = frame ? decodeFromFrame(m, sig, frame) : null;
    if (v !== null && Number.isFinite(v)) {
      c.read = v;
      c.value = applyConvert(v, c.convert);
      c.plausible = isPlausible(channel, c.value);
    }
  }
  if (hit.doubt) c.byName = hit.doubt;
  else if (doubtfulMessage(channel, m.name)) c.byName = `It is in the message "${m.name}", so it may be something else`;
  else if (c.input && c.received === null) c.byName = `By its name, "${m.name}" is a message to the ECU, not from it`;
  const place = placeDoubt(m, sig, facts);
  const unit = unitDoubt(channel, sig, hit, facts, c.read);
  const value = unit ? '' : valueDoubt(channel, sig, c.convert);
  // 0 can be a sensor that is not there or an engine that is off: that says nothing about the mapping.
  const now = !unit && c.plausible === false && c.read !== sig.offset
    ? `It reads ${Number(c.value.toPrecision(4))}${channel.unit && ` ${channel.unit}`} now, which cannot be right` : '';
  if (unit) c.units = unit.units;
  c.reasons = [c.byName, place, unit?.why, value, now].filter(Boolean);
  return c;
}

// How clear the name is; lower is better. What is in doubt by its name comes after all others.
const standing = (c) => (c.byName ? 10 : 0) + (c.input ? 5 : 0) + c.rank;

/**
 * Every signal that could be `channel`, best first. Each candidate:
 * { msg, ext, msgName, signal, unit, convert, note, rank, received, value, plausible, reasons, units }.
 * `reasons`: what is in doubt about it, as sentences without their full stop; `units`: those to choose from when its
 * unit is in doubt, else null; `read`: the value on the bus before the conversion.
 * `rejected` collects the signals that have the name but cannot be it, with the reason.
 */
export function candidatesFor(channel, signalsLayer, live, rejected = [], facts = readLayer(signalsLayer)) {
  const out = [];
  for (const found of facts.hits.get(channel.id)) {
    const { m, sig, hit } = found;
    const why = rejectReason(channel, m, sig);
    if (!why) out.push(makeCandidate(channel, found, facts, live));
    else if (!hit.doubt) rejected.push({ channel: channel.id, msg: m.id, ext: !!m.ext, msgName: m.name, signal: sig.name, reason: why });
  }
  const liveTier = (c) => (c.received === false ? 2 : c.plausible === false ? 1 : 0);
  return out.sort((a, b) => liveTier(a) - liveTier(b) || standing(a) - standing(b) || a.reasons.length - b.reasons.length
    || a.muxed - b.muxed || (a.ext - b.ext) || a.msg - b.msg || a.index - b.index);
}

// ---- the choice ------------------------------------------------------------------------------------

const sentence = (list) => list.map((t) => `${t}.`).join(' ');

// The one signal that `list` (candidates of a channel, best first) leaves, or what to ask: { best } or { doubt }.
function decide(channel, list, facts) {
  // Impossible values only count when there is nothing else.
  const possible = list.filter((c) => c.plausible !== false);
  const left = possible.length ? possible : list;
  // A second name for the same bits is the same signal.
  const all = left.filter((c, i) => !left.slice(0, i).some((b) => b.msg === c.msg && b.ext === c.ext && sameLayout(b.sig, c.sig) && !b.byName === !c.byName));
  const clear = all.filter((c) => !c.byName);
  let ask = clear.length ? clear.filter((c) => standing(c) === standing(clear[0])) : all;
  let why = '';
  if (ask.length === 1) {
    const [best] = ask;
    const lost = facts.lost.get(channel.id);
    // "Air_Temp" beside "Intake_Air_Temp_2": the clearer name is in doubt, the other says too little.
    const better = best.rank === 2 ? all.filter((c) => c.byName && c.rank < 2) : [];
    if (lost) why = `Line ${lost.line} of the file has "${lost.name}", which can be it too, but that line cannot be read.`;
    if (!lost && !best.reasons.length && !better.length) return { best };
    if (better.length) ask = [best, ...better];
    else if (clear.length > 1) ask = clear;
  }
  // With one candidate its reasons are the answer; with more they are said for each.
  why = [ask.length > 1 ? `${ask.length} signals can be this.` : sentence(ask[0].reasons), why].filter(Boolean).join(' ');
  return { doubt: { channel: channel.id, why, candidates: ask.slice(0, 8).map((c) => pick(c, ask.length > 1)), more: Math.max(0, ask.length - 8) } };
}

/**
 * Maps channels to signals.
 * @param {object} signalsLayer  signals.json, with the corrections of the user in it (withCorrections)
 * @param {{frames?: object[], only?: string[]}} [opts]
 *        frames: GET /api/frames `frames`; only: map just these channel ids
 * @returns {{channels: object, found: object[], doubts: object[], notReceived: object[],
 *            rejected: object[], live: boolean, busMismatch: boolean}}
 *   channels: { id: {msg, ext, signal, convert} } for buildMapping();
 *   found: per mapped channel the chosen candidate with `channel` and `alternatives`;
 *   doubts: per channel that is left to the user { channel, why, candidates, more }: the candidates as
 *   candidatesFor() gives them, best first, with `why` for each when there is more than one; more: how many
 *   there are beyond those;
 *   notReceived: channels whose only candidates are in messages that are not on the bus
 *   (with live data only; those channels are not mapped);
 *   busMismatch: there was CAN data, but none of it is a message of this DBC (another ECU,
 *   or the wrong DBC): the live data is ignored then.
 */
export function autoMap(signalsLayer, opts = {}) {
  const live = framesByKey(opts.frames);
  let isLive = live.size > 0;
  const busMismatch = isLive && !(signalsLayer.messages || []).some((m) => live.has(frameKey(m.id, m.ext)));
  if (busMismatch) isLive = false;
  const only = opts.only ? new Set(opts.only) : null;
  const facts = readLayer(signalsLayer);
  const channels = {};
  const found = [];
  const doubts = [];
  const notReceived = [];
  const rejected = [];
  for (const ch of CHANNELS) {
    if (only && !only.has(ch.id)) continue;
    const list = candidatesFor(ch, signalsLayer, isLive ? live : null, rejected, facts);
    const usable = isLive ? list.filter((c) => c.received) : list;
    if (!usable.length) {
      if (list.length) notReceived.push({ channel: ch.id, ...pick(list[0]) });
      continue;
    }
    const { best, doubt } = decide(ch, usable, facts);
    if (doubt) {
      doubts.push(doubt);
      continue;
    }
    channels[ch.id] = { msg: best.msg, ext: best.ext, signal: best.signal, convert: best.convert };
    found.push({ channel: ch.id, ...pick(best), alternatives: list.length - 1 });
  }
  return { channels, found, doubts, notReceived, rejected, live: isLive, busMismatch };
}

function pick(c, withWhy = false) {
  return {
    msg: c.msg, ext: c.ext, msgName: c.msgName, signal: c.signal, unit: c.unit, convert: c.convert,
    note: c.note, received: c.received, read: c.read, value: c.value, plausible: c.plausible, units: c.units,
    why: withWhy ? sentence(c.reasons) : '',
  };
}

/**
 * What autoMap() did, for the page: a headline such as "12 channels mapped · 3 messages not
 * received", the facts per channel, and `namesOnly`: why the names alone decided, as a
 * sentence ('' when CAN data decided).
 */
export function summarize(result) {
  const notMsgs = new Set(result.notReceived.map((n) => frameKey(n.msg, n.ext)));
  const parts = [`${result.found.length} channel${result.found.length === 1 ? '' : 's'} mapped`];
  if (result.doubts.length) parts.push(`${result.doubts.length} to choose yourself`);
  if (result.live && notMsgs.size) parts.push(`${notMsgs.size} message${notMsgs.size === 1 ? '' : 's'} not received`);
  const implausible = result.found.filter((f) => f.plausible === false);
  if (implausible.length) parts.push(`${implausible.length} with an unlikely value`);
  return {
    headline: parts.join(' · '),
    live: result.live,
    namesOnly: result.busMismatch
      ? 'There is CAN data, but none of it is a message of this DBC. Is it the DBC of the ECU on this bus? The signals were chosen by their names only.'
      : result.live ? '' : 'There was no CAN data, so the signals were chosen by their names only.',
    implausible: implausible.map((f) => f.channel),
    notReceivedMessages: [...notMsgs],
  };
}
