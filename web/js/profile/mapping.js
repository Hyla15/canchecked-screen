// mapping.json (layer 3 of a profile, see docs/profile-schema.md): building it, keeping it
// when a new version of the DBC arrives, and the edits of the Advanced section. Pure
// functions (no DOM), tested with node (test/js/mapping.test.mjs).

import { frameKey, idText } from '../dbc/can_id.js';
import { autoMap } from './automap.js';
import { CHANNELS, channelById } from './channels.js';
import { conversionFor, unitConversion } from './units.js';

export const MAPPING_SCHEMA = 1;

/** The fields of a signal that decide its decoded value; kept per mapped channel. */
export const SNAPSHOT_FIELDS = ['start', 'len', 'order', 'signed', 'type', 'factor', 'offset', 'unit'];

/** Fields an override may set (`set` in mapping.json overrides). */
export const OVERRIDE_FIELDS = ['msg', 'ext', 'start', 'len', 'order', 'signed', 'type', 'factor', 'offset', 'unit'];

export function signalSnapshot(sig) {
  const out = {};
  for (const f of SNAPSHOT_FIELDS) out[f] = f === 'type' ? (sig.type || 'int') : (f === 'unit' ? (sig.unit || '') : sig[f]);
  return out;
}

export function sameRef(a, b) {
  return !!a && !!b && a.msg === b.msg && !!a.ext === !!b.ext && a.signal === b.signal;
}

export function refOf(o) {
  return { msg: o.msg, ext: !!o.ext, signal: o.signal };
}

export function emptyMapping() {
  return { schema: MAPPING_SCHEMA, channels: {}, overrides: [], manual: [], snapshot: {} };
}

/** Whether `o` names a signal (a damaged file may hold anything). */
const isRef = (o) => !!o && typeof o === 'object' && Number.isInteger(o.msg) && typeof o.signal === 'string' && o.signal !== '';
const refsOf = (list) => (Array.isArray(list) ? list.filter(isRef) : []);

/** A copy of mapping.json with every list present, without the entries that name no signal
 * (a channel that is null was switched off). */
export function normalizeMapping(m) {
  const out = emptyMapping();
  if (!m) return out;
  out.channels = Object.fromEntries(Object.entries(m.channels || {}).filter(([, c]) => c === null || isRef(c)).map(([ch, c]) => [ch, c && { ...c }]));
  out.overrides = refsOf(m.overrides).map((o) => ({ ...refOf(o), set: { ...(o.set || {}) } }));
  out.manual = refsOf(m.manual).map((s) => ({ ...refOf(s), dlc: s.dlc ?? 8, def: { ...s.def } }));
  out.snapshot = { ...(m.snapshot || {}) };
  return out;
}

/** The signals.json entry for a reference: { msg, sig } or null. (A DBC can have two messages with one identifier.) */
export function findSignal(signalsLayer, ref) {
  for (const msg of signalsLayer?.messages || []) {
    if (msg.id !== ref.msg || !!msg.ext !== !!ref.ext) continue;
    const sig = msg.signals.find((s) => s.name === ref.signal);
    if (sig) return { msg, sig };
  }
  return null;
}

/** The signals layer with the corrections of the user in it, for the automatic mapping. A signal that is moved
 * to another message stays where the DBC has it: that is the name it is known by. */
export function withCorrections(signalsLayer, mapping) {
  const sets = new Map((mapping?.overrides || []).map((o) => {
    const { msg, ext, ...set } = o.set || {};
    return [`${frameKey(o.msg, o.ext)}:${o.signal}`, set];
  }));
  if (!sets.size) return signalsLayer;
  return {
    ...signalsLayer,
    messages: (signalsLayer.messages || []).map((m) => ({
      ...m, signals: m.signals.map((s) => ({ ...s, ...sets.get(`${frameKey(m.id, m.ext)}:${s.name}`) })),
    })),
  };
}

export function findManual(mapping, ref) {
  return (mapping.manual || []).find((s) => sameRef(s, ref)) || null;
}

/**
 * The definition the dashboard decodes for a reference: a manual signal or the DBC signal,
 * with the override applied. Returns { msg, ext, name, dlc, sig, source, overridden } or null;
 * `msg`/`ext` is the message it is read from (an override may move it).
 */
export function effectiveSignal(signalsLayer, mapping, ref) {
  const manual = findManual(mapping, ref);
  let base;
  let dlc = 8;
  let source;
  let message = null;
  if (manual) {
    base = { name: manual.signal, type: 'int', ...manual.def };
    dlc = manual.dlc ?? 8;
    source = 'manual';
  } else {
    const found = findSignal(signalsLayer, ref);
    if (!found) return null;
    base = found.sig;
    dlc = found.msg.dlc;
    message = found.msg;
    source = 'dbc';
  }
  const sig = { ...base };
  let msg = ref.msg;
  let ext = !!ref.ext;
  const ov = (mapping.overrides || []).find((o) => sameRef(o, ref));
  if (ov) {
    for (const [k, v] of Object.entries(ov.set || {})) {
      if (k === 'msg') msg = v;
      else if (k === 'ext') ext = !!v;
      else if (OVERRIDE_FIELDS.includes(k)) sig[k] = v;
    }
  }
  return { msg, ext, name: ref.signal, dlc, sig, source, overridden: !!ov, message };
}

/**
 * mapping.json for channels { id: {msg, ext, signal, convert} } chosen by autoMap() or by
 * hand (the seed tables in tools/profiles/). `convert` as in setChannel(). Every reference
 * must be a DBC signal or a manual signal of `base`, else it throws.
 */
export function buildMapping(signalsLayer, channelTable, { auto = false, base = null } = {}) {
  const out = normalizeMapping(base);
  for (const [ch, ref] of Object.entries(channelTable)) setChannel(out, signalsLayer, ch, ref, { auto, convert: ref.convert });
  return out;
}

/**
 * Maps channel `ch` to `ref` ({msg, ext, signal}), or unmaps it with ref = null (kept as
 * null, so a new DBC does not map it again by itself). The conversion follows from the
 * signal's unit, with its correction applied; only a mapping made by hand (not `auto`) can
 * set its own with `convert` (null: none).
 */
export function setChannel(mapping, signalsLayer, ch, ref, { auto = false, convert } = {}) {
  const channel = channelById(ch);
  if (!channel) throw new Error(`Unknown channel ${ch}.`);
  if (!ref) {
    mapping.channels[ch] = null;
    delete mapping.snapshot[ch];
    return;
  }
  const full = refOf(ref);
  const manual = findManual(mapping, full);
  const found = manual ? null : findSignal(signalsLayer, full);
  if (!manual && !found) throw new Error(`Channel ${ch}: signal ${full.signal} not found in message ${full.msg}.`);
  const derived = auto || convert === undefined;
  mapping.channels[ch] = {
    ...full, auto,
    convert: derived ? conversionFor(effectiveSignal(signalsLayer, mapping, full).sig.unit, channel) : convert,
  };
  if (found) mapping.snapshot[ch] = { ...full, ...signalSnapshot(found.sig) };
  else delete mapping.snapshot[ch];
}

/**
 * What a person chose when the automatic mapping was in doubt (one of autoMap().doubts): one of its candidates,
 * or null for none of them. `unit`: the one that was chosen when the unit was in doubt; it becomes a correction of
 * the signal, so it also counts after a new version of the DBC. What was chosen before is undone.
 */
export function chooseCandidate(mapping, signalsLayer, doubt, candidate, unit = null) {
  for (const c of doubt.candidates.filter((x) => x.units)) {
    const ref = refOf(c);
    const now = candidate && sameRef(candidate, c) ? unit : c.unit;
    setOverrideField(mapping, ref, 'unit', now === (findSignal(signalsLayer, ref)?.sig.unit || '') ? undefined : now);
    followUnit(mapping, signalsLayer, ref);  // other channels that show it
  }
  setChannel(mapping, signalsLayer, doubt.channel, candidate && refOf(candidate));
}

/** Channel ids that are mapped to a signal. */
export function mappedChannels(mapping) {
  return Object.keys(mapping.channels || {}).filter((ch) => mapping.channels[ch]);
}

// ---- a new version of the DBC ------------------------------------------------------------

function snapshotDiff(before, after) {
  const out = [];
  for (const f of SNAPSHOT_FIELDS) {
    const a = before[f] ?? (f === 'type' ? 'int' : (f === 'unit' ? '' : undefined));
    const b = after[f];
    if (a !== b) out.push({ field: f, from: a, to: b });
  }
  return out;
}

const FIELD_NAMES = {
  start: 'start bit', len: 'length', order: 'byte order', signed: 'sign', type: 'type',
  factor: 'factor', offset: 'offset', unit: 'unit',
};

export function diffText(diff) {
  return diff.map((d) => {
    const show = (v) => (d.field === 'signed' ? (v ? 'signed' : 'unsigned') : (v === '' ? '(none)' : String(v)));
    return `${FIELD_NAMES[d.field] || d.field} ${show(d.from)} → ${show(d.to)}`;
  }).join(', ');
}

/**
 * How a signal that was chosen by hand for `channel` converts now that its unit went from `was` to `now`: { convert }, or
 * null when the new unit does not go with the channel. `convert`: how it did, which can have been typed; that is kept as
 * long as the unit means the same.
 */
function convertAfter(convert, was, now, channel) {
  const about = (unit) => {
    const c = unitConversion(unit, channel.quantity);
    const { scale = 1, offset = 0 } = conversionFor(unit, channel) || {};
    return { fits: c.ok && (c.note === '' || c.note === 'converted'), scale, offset };
  };
  const [a, b] = [about(was), about(now)];
  if (a.fits === b.fits && a.scale === b.scale && a.offset === b.offset) return { convert };
  return b.fits ? { convert: conversionFor(now, channel) } : null;
}

/**
 * Keeps the mapping when a new version of the DBC replaces the old one.
 *  - A mapped signal that still exists stays mapped; if it is defined differently than when
 *    it was mapped (snapshot), that is reported. With another unit it converts from that, also when
 *    its conversion was typed, which was for the old one.
 *  - A mapped signal that is gone: when exactly one message has a signal of that name, the
 *    mapping follows it ("moved"); otherwise an automatic mapping is made again, and a
 *    mapping made by hand stays as it is (the channel then shows "--").
 *  - Channels that were not mapped (and not switched off by hand) are mapped automatically.
 *  - Where the automatic mapping is in doubt, also about a signal it chose before that moved or got another
 *    unit, the channel stays without a signal, and `doubts` has what the user can choose from.
 *  - Corrections and manual signals are kept; corrections of signals that are gone or changed
 *    are reported.
 * @param {object} oldMapping   mapping.json of the profile
 * @param {object} newSignals   signals.json of the new DBC
 * @param {{oldSignals?: object, frames?: object[], screenKeys?: string[]}} [opts]
 * @returns {{mapping: object, changes: {kind: string, channel?: string, text: string}[], doubts: object[]}}
 */
export function updateMapping(oldMapping, newSignals, opts = {}) {
  const mapping = normalizeMapping(oldMapping);
  const changes = [];
  const label = (ch) => channelById(ch)?.label || ch;
  const toRemap = new Map();  // channel -> what happened to its signal
  const corrected = withCorrections(newSignals, mapping);
  // Whether the automatic mapping would choose this signal for the channel now, by itself.
  const stillClear = (ch, ref) => autoMap(corrected, { only: [ch] }).found.some((f) => sameRef(f, ref));
  const oldUnit = (ref, snap) => overrideOf(mapping, ref)?.set.unit ?? snap.unit ?? '';
  const mapAgain = (ch, why) => {
    toRemap.set(ch, why);
    delete mapping.channels[ch];
    delete mapping.snapshot[ch];
  };

  for (const ch of Object.keys(mapping.channels)) {
    const m = mapping.channels[ch];
    const channel = channelById(ch);
    if (!m || !channel) continue;
    const ref = refOf(m);
    if (findManual(mapping, ref)) continue;  // not from the DBC
    const found = findSignal(newSignals, ref);
    if (found) {
      const snap = mapping.snapshot[ch];
      const now = signalSnapshot(found.sig);
      const diff = snap ? snapshotDiff(snap, now) : [];
      let note = '';
      if (m.auto && diff.some((d) => d.field === 'unit')) {
        if (!stillClear(ch, ref)) {
          mapAgain(ch, `the unit of its signal ${ref.signal} is another one`);
          continue;
        }
        m.convert = conversionFor(effectiveSignal(newSignals, mapping, ref).sig.unit, channel);
        note = m.convert ? ` The value is now converted from ${m.convert.from}.` : '';
      } else if (diff.some((d) => d.field === 'unit')) {
        const before = JSON.stringify(m.convert ?? null);
        const next = convertAfter(m.convert ?? null, oldUnit(ref, snap), effectiveSignal(newSignals, mapping, ref).sig.unit, channel);
        if (!next) {
          mapAgain(ch, `its signal ${ref.signal} is in another unit now, which does not go with it`);
          continue;
        }
        m.convert = next.convert;
        if (JSON.stringify(m.convert) !== before) note = m.convert ? ` The value is now converted from ${m.convert.from}.` : ' The value is not converted any more.';
      }
      if (diff.length) {
        changes.push({
          kind: 'changed', channel: ch,
          text: `${label(ch)}: ${ref.signal} is defined differently in the new DBC (${diffText(diff)}).${note}`,
        });
      }
      mapping.snapshot[ch] = { ...ref, ...now };
      continue;
    }
    const elsewhere = [];
    for (const msg of newSignals.messages || []) {
      for (const s of msg.signals) if (s.name === ref.signal) elsewhere.push({ msg, sig: s });
    }
    const to = elsewhere.length === 1 ? elsewhere[0] : null;
    const next = to && { msg: to.msg.id, ext: !!to.msg.ext, signal: ref.signal };
    const snap = oldMapping.snapshot?.[ch];
    // By hand: a correction stays with the message it was made for, so here the unit is that of the DBC.
    const by = next && !m.auto && (snap ? convertAfter(m.convert ?? null, oldUnit(ref, snap), to.sig.unit || '', channel) : { convert: m.convert });
    if (next && !m.auto && !by) {
      mapAgain(ch, `its signal ${ref.signal} moved to ${to.msg.name} and is in another unit now, which does not go with it`);
    } else if (next && (!m.auto || stillClear(ch, next))) {
      setChannel(mapping, newSignals, ch, next, { auto: !!m.auto, convert: m.auto ? undefined : by.convert });
      const diff = snap ? snapshotDiff(snap, signalSnapshot(to.sig)) : [];
      changes.push({
        kind: 'moved', channel: ch,
        text: `${label(ch)}: ${ref.signal} moved from message ${idText(ref.msg, ref.ext)} to ${idText(next.msg, next.ext)} (${to.msg.name})${diff.length ? `, and is defined differently (${diffText(diff)})` : ''}.`,
      });
    } else if (m.auto) {
      mapAgain(ch, to ? `its signal ${ref.signal} moved to ${to.msg.name}` : 'its signal is gone');
    } else {
      changes.push({
        kind: 'missing', channel: ch,
        text: `${label(ch)}: ${ref.signal} (message ${idText(ref.msg, ref.ext)}) is not in the new DBC. You chose it by hand, so it stays; the value shows "--" until you choose another signal.`,
      });
    }
  }

  // Channels that are free now: the ones whose signal is gone, and the ones never mapped.
  const free = CHANNELS.map((c) => c.id).filter((ch) => !(ch in mapping.channels) || toRemap.has(ch));
  const auto = autoMap(corrected, { only: free, frames: opts.frames });
  for (const f of auto.found) {
    setChannel(mapping, newSignals, f.channel, f, { auto: true });
    const was = toRemap.get(f.channel);
    changes.push({
      kind: was ? 'remapped' : 'new', channel: f.channel,
      text: was
        ? `${label(f.channel)}: ${was}; now ${f.signal} in ${f.msgName}.`
        : `${label(f.channel)}: newly found, ${f.signal} in ${f.msgName}.`,
    });
  }
  for (const [ch, was] of toRemap) {
    if (mapping.channels[ch]) continue;
    if (auto.doubts.some((d) => d.channel === ch)) {
      changes.push({ kind: 'unmapped', channel: ch, text: `${label(ch)}: ${was}. Which one it is now is not certain: choose it yourself.` });
      continue;
    }
    const n = auto.notReceived.find((x) => x.channel === ch);
    changes.push({
      kind: 'unmapped', channel: ch,
      text: n
        ? `${label(ch)}: ${was}. ${n.signal} in ${n.msgName} would fit, but that message is not on the bus now, so ${label(ch)} is not shown.`
        : `${label(ch)}: ${was}, and no other signal was found. It is no longer shown.`,
    });
  }
  if (auto.busMismatch) {
    changes.unshift({ kind: 'bus', text: 'None of the messages of the new DBC are on the CAN bus now. Is it the DBC of this ECU? Signals were chosen by their names only.' });
  }

  for (const o of mapping.overrides) {
    const found = findSignal(newSignals, o);
    if (!found) {
      if (!findManual(mapping, o)) {
        changes.push({ kind: 'override-missing', text: `Correction of ${o.signal} (message ${idText(o.msg, o.ext)}): that signal is not in the new DBC. The correction is kept but does nothing.` });
      }
      continue;
    }
    const before = opts.oldSignals ? findSignal(opts.oldSignals, o) : null;
    if (before) {
      const diff = snapshotDiff(signalSnapshot(before.sig), signalSnapshot(found.sig));
      if (diff.length) {
        changes.push({ kind: 'override-changed', text: `${o.signal} has a correction, and the new DBC defines it differently (${diffText(diff)}). Check whether the correction is still needed.` });
      }
    }
  }

  for (const key of opts.screenKeys || []) {
    const m = /^(x?)(\d+):(.+)$/.exec(key);
    if (!m) continue;
    const ref = { msg: Number(m[2]), ext: m[1] === 'x', signal: m[3] };
    if (!findSignal(newSignals, ref) && !findManual(mapping, ref)) {
      changes.push({ kind: 'screen-missing', text: `The screen shows ${ref.signal} (message ${idText(ref.msg, ref.ext)}), which is not in the new DBC: it shows "--".` });
    }
  }
  return { mapping, changes, doubts: auto.doubts };
}

// ---- Advanced: corrections and manual signals --------------------------------------------

export function overrideOf(mapping, ref) {
  return (mapping.overrides || []).find((o) => sameRef(o, ref)) || null;
}

/**
 * Sets one field of the correction of `ref`; value undefined removes that field (the DBC
 * value applies again). A correction without fields is removed.
 */
export function setOverrideField(mapping, ref, field, value) {
  if (!OVERRIDE_FIELDS.includes(field)) throw new Error(`Cannot correct ${field}.`);
  let ov = overrideOf(mapping, ref);
  if (!ov) {
    if (value === undefined) return;
    ov = { ...refOf(ref), set: {} };
    mapping.overrides.push(ov);
  }
  if (value === undefined) delete ov.set[field];
  else ov.set[field] = value;
  if (field === 'msg' && value === undefined) delete ov.set.ext;
  if (!Object.keys(ov.set).length) removeOverride(mapping, ref);
}

/**
 * After the unit of `ref` changed (a correction): the channels that show it convert from the
 * new unit. Returns the ids of the channels whose conversion changed.
 */
export function followUnit(mapping, signalsLayer, ref) {
  const changed = [];
  const e = effectiveSignal(signalsLayer, mapping, ref);
  if (!e) return changed;
  for (const [ch, m] of Object.entries(mapping.channels)) {
    if (!m || !sameRef(m, ref)) continue;
    const convert = conversionFor(e.sig.unit || '', channelById(ch));
    if (JSON.stringify(convert) !== JSON.stringify(m.convert ?? null)) {
      m.convert = convert;
      changed.push(ch);
    }
  }
  return changed;
}

export function removeOverride(mapping, ref) {
  mapping.overrides = (mapping.overrides || []).filter((o) => !sameRef(o, ref));
}

export const MANUAL_DEFAULT = { start: 0, len: 16, order: 'intel', signed: false, type: 'int', factor: 1, offset: 0, unit: '' };

/** Checks a manual signal; returns an English message, or '' when it is fine. */
export function checkManual(s, signalsLayer, mapping, replacing = null) {
  if (!s.signal || !/^[A-Za-z0-9_]{1,64}$/.test(s.signal)) return 'Give the signal a name of letters, digits and _ (at most 64).';
  if (!Number.isInteger(s.msg) || s.msg < 0 || s.msg > (s.ext ? 0x1fffffff : 0x7ff)) {
    return s.ext ? 'An extended identifier is 0 to 0x1FFFFFFF.' : 'A standard identifier is 0 to 0x7FF.';
  }
  const d = s.def;
  if (!Number.isInteger(d.start) || d.start < 0 || d.start > 63) return 'The start bit is 0 to 63.';
  if (!Number.isInteger(d.len) || d.len < 1 || d.len > 64) return 'The length is 1 to 64 bits.';
  if (!(Number.isFinite(d.factor) && d.factor !== 0)) return 'The factor must be a number other than 0.';
  if (!Number.isFinite(d.offset)) return 'The offset must be a number.';
  if (!Number.isInteger(s.dlc) || s.dlc < 1 || s.dlc > 8) return 'The message length is 1 to 8 bytes.';
  const clash = (findSignal(signalsLayer, s) && 'the DBC') || (findManual(mapping, s) && !sameRef(replacing, s) && 'your own signals');
  if (clash) return `Message ${idText(s.msg, s.ext)} already has a signal ${s.signal} in ${clash}.`;
  return '';
}

/** Adds or replaces (when `replacing` is its old reference) a manual signal. */
export function putManual(mapping, s, replacing = null) {
  const entry = { ...refOf(s), dlc: s.dlc ?? 8, def: { ...MANUAL_DEFAULT, ...s.def } };
  const at = replacing ? mapping.manual.findIndex((m) => sameRef(m, replacing)) : -1;
  if (at >= 0) mapping.manual[at] = entry;
  else mapping.manual.push(entry);
  if (replacing && !sameRef(replacing, entry)) {
    // Follow the rename in channels and corrections.
    for (const ch of Object.keys(mapping.channels)) {
      if (mapping.channels[ch] && sameRef(mapping.channels[ch], replacing)) Object.assign(mapping.channels[ch], refOf(entry));
    }
    for (const o of mapping.overrides) if (sameRef(o, replacing)) Object.assign(o, refOf(entry));
  }
}

/** Removes a manual signal; channels mapped to it become unmapped. */
export function removeManual(mapping, ref) {
  mapping.manual = mapping.manual.filter((m) => !sameRef(m, ref));
  for (const ch of Object.keys(mapping.channels)) {
    if (mapping.channels[ch] && sameRef(mapping.channels[ch], ref)) mapping.channels[ch] = null;
  }
  removeOverride(mapping, ref);
}

/**
 * signals.json as the dashboard decodes it: corrections applied and own signals added. A
 * signal that a correction moves to another CAN message is listed under that message. Every
 * signal gets `ref` ({msg, ext, signal}: its name in value keys, which does not move) and
 * `origin` ('dbc' or 'manual'); `corrected` is true when a correction applies.
 */
export function effectiveLayer(signalsLayer, mapping) {
  const m = normalizeMapping(mapping);
  const out = new Map();
  const messageFor = (id, ext, template) => {
    const k = frameKey(id, ext);
    if (!out.has(k)) {
      out.set(k, template
        ? { ...template, signals: [] }
        : { id, ext: !!ext, name: 'Own signals', dlc: 0, signals: [], own: true });
    }
    return out.get(k);
  };
  for (const msg of signalsLayer?.messages || []) messageFor(msg.id, msg.ext, msg);
  const place = (ref, origin) => {
    const e = effectiveSignal(signalsLayer, m, ref);
    if (!e) return;
    const target = messageFor(e.msg, e.ext, null);
    if (target.own) target.dlc = Math.max(target.dlc, e.dlc);  // a message only of own or moved signals
    target.signals.push({ ...e.sig, name: ref.signal, ref: refOf(ref), origin, corrected: e.overridden });
  };
  for (const msg of signalsLayer?.messages || []) {
    for (const s of msg.signals) place({ msg: msg.id, ext: !!msg.ext, signal: s.name }, 'dbc');
  }
  for (const s of m.manual) place(s, 'manual');
  return {
    ...(signalsLayer || { schema: 1 }),
    messages: [...out.values()].filter((x) => x.signals.length || !x.own)
      .sort((a, b) => (a.ext - b.ext) || (a.id - b.id)),
  };
}
