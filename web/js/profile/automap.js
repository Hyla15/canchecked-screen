// Automatic mapping of DBC signals to logical channels (runs in the browser and in Node).
//
// For each channel, every signal whose name is one of the channel's aliases is a candidate
// (web/js/profile/channels.js). A candidate is dropped when its unit measures something
// else, when its DBC range cannot hold a plausible value, or when it is a single bit. Of the
// rest, the best one wins:
//   1. with live CAN data: a message that is on the bus beats one that is not (those are not
//      mapped at all), and a plausible value beats an implausible one;
//   2. the earlier alias (the more specific name);
//   3. a message whose name does not suggest an input to the ECU ("ME1_In_1");
//   4. a unit that is given and known;
//   5. not multiplexed, then the lower CAN ID.

import { decodeSignal, hexToBytes } from '../dbc/decode.js';
import { CHANNELS, aliasRank } from './channels.js';
import { conversionFor, unitConversion } from './units.js';

export function frameKey(id, ext) {
  return `${ext ? 'x' : ''}${id}`;
}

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
  const words = String(messageName || '')
    .replace(/([a-z0-9])([A-Z])/g, '$1 $2')
    .toLowerCase()
    .split(/[^a-z0-9]+/);
  return words.some((w) => INPUT_WORDS.has(w));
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

function applyConvert(value, convert) {
  return convert ? value * convert.scale + convert.offset : value;
}

// Why a signal cannot be this channel, or '' if it can.
function rejectReason(channel, sig) {
  if (sig.len < 2) return 'a single bit';
  const unit = unitConversion(sig.unit, channel.quantity);
  if (!unit.ok) return `its unit "${sig.unit}" is not a ${channel.quantity === 'vehicleSpeed' ? 'speed' : channel.quantity}`;
  if (channel.quantity === 'bitmask' && (sig.factor !== 1 || sig.offset !== 0 || (sig.type && sig.type !== 'int'))) {
    return 'a bit mask has no scaling';
  }
  if (sig.min !== null && sig.min !== undefined && sig.max !== null && sig.max !== undefined) {
    const a = sig.min * unit.scale + unit.offset;
    const b = sig.max * unit.scale + unit.offset;
    const lo = Math.min(a, b);
    const hi = Math.max(a, b);
    if (hi < channel.min || lo > channel.max) {
      return `its range ${sig.min} to ${sig.max} cannot hold a plausible value`;
    }
  }
  return '';
}

/**
 * Every signal that could be `channel`, best first. Each candidate:
 * { msg, ext, msgName, signal, unit, convert, note, rank, received, value, plausible }.
 * `rejected` collects the name matches that were dropped, with the reason.
 */
export function candidatesFor(channel, signalsLayer, live, rejected = []) {
  const out = [];
  for (const m of signalsLayer.messages || []) {
    m.signals.forEach((sig, index) => {
      const rank = aliasRank(channel, sig.name);
      if (rank < 0) return;
      const why = rejectReason(channel, sig);
      if (why) {
        rejected.push({ channel: channel.id, msg: m.id, ext: !!m.ext, msgName: m.name, signal: sig.name, reason: why });
        return;
      }
      const convert = conversionFor(sig.unit, channel);
      const c = {
        msg: m.id, ext: !!m.ext, msgName: m.name, signal: sig.name, unit: sig.unit || '', convert,
        note: unitConversion(sig.unit, channel.quantity).note, rank, index,
        muxed: !!(sig.mux && sig.mux.switch), input: looksLikeInput(m.name),
        received: null, value: null, plausible: null,
      };
      if (live && live.size) {
        const frame = live.get(frameKey(m.id, m.ext));
        c.received = !!frame;
        if (frame) {
          const v = decodeFromFrame(m, sig, frame);
          if (v !== null && Number.isFinite(v)) {
            c.value = applyConvert(v, convert);
            c.plausible = isPlausible(channel, c.value);
          }
        }
      }
      out.push(c);
    });
  }
  const liveTier = (c) => {
    if (c.received === null) return 0;
    if (!c.received) return 3;
    if (c.plausible === true) return 0;
    return c.plausible === null ? 1 : 2;
  };
  const unitTier = (c) => ({ '': 0, converted: 0, unitless: 1, unknown: 2 }[c.note] ?? 2);
  out.sort((a, b) => liveTier(a) - liveTier(b) || a.rank - b.rank || a.input - b.input
    || unitTier(a) - unitTier(b) || a.muxed - b.muxed || (a.ext - b.ext) || a.msg - b.msg
    || a.index - b.index);
  return out;
}

/**
 * Maps channels to signals.
 * @param {object} signalsLayer  signals.json
 * @param {{frames?: object[], only?: string[]}} [opts]  frames: GET /api/frames `frames`;
 *        only: map just these channel ids
 * @returns {{channels: object, found: object[], notReceived: object[], rejected: object[],
 *            live: boolean}}
 *   channels: { id: {msg, ext, signal, convert} } for buildMapping();
 *   found: per mapped channel the chosen candidate with `channel` and `alternatives`;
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
  const channels = {};
  const found = [];
  const notReceived = [];
  const rejected = [];
  for (const ch of CHANNELS) {
    if (only && !only.has(ch.id)) continue;
    const list = candidatesFor(ch, signalsLayer, isLive ? live : null, rejected);
    const usable = isLive ? list.filter((c) => c.received) : list;
    if (!usable.length) {
      if (list.length) notReceived.push({ channel: ch.id, ...pick(list[0]) });
      continue;
    }
    const best = usable[0];
    channels[ch.id] = { msg: best.msg, ext: best.ext, signal: best.signal, convert: best.convert };
    found.push({ channel: ch.id, ...pick(best), alternatives: list.length - 1 });
  }
  return { channels, found, notReceived, rejected, live: isLive, busMismatch };
}

function pick(c) {
  return {
    msg: c.msg, ext: c.ext, msgName: c.msgName, signal: c.signal, unit: c.unit, convert: c.convert,
    note: c.note, received: c.received, value: c.value, plausible: c.plausible,
  };
}

/** CAN identifier as text: 0x360, or 0x18FF0A00 for an extended one. */
export function idText(id, ext) {
  return ext ? `0x${id.toString(16).toUpperCase().padStart(8, '0')}` : `0x${id.toString(16).toUpperCase().padStart(3, '0')}`;
}

/**
 * What autoMap() did, for the page: a headline such as "12 channels mapped · 3 messages not
 * received", the facts per channel, and `namesOnly`: why the names alone decided, as a
 * sentence ('' when CAN data decided).
 */
export function summarize(result) {
  const notMsgs = new Set(result.notReceived.map((n) => frameKey(n.msg, n.ext)));
  const parts = [`${result.found.length} channel${result.found.length === 1 ? '' : 's'} mapped`];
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
