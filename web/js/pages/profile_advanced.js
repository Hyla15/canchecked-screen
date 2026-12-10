// Advanced settings of the active profile (part of the Profiles tab): which signal each
// channel shows and how its unit converts, corrections of DBC signals (each field with the
// DBC's own value and a reset), own signals for what the DBC lacks, and the CAN speed.
// Edits stay in a draft (kept in this browser tab) until Save; then mapping.json (and
// profile.json for the CAN speed) go to the dashboard in one commit.

import { autoMap, candidatesFor, idText, summarize } from '../profile/automap.js';
import { CHANNELS, channelById } from '../profile/channels.js';
import { liveFrames, readJsonFile, storeProfile } from '../profile/device.js';
import { nowIso } from '../profile/files.js';
import {
  MANUAL_DEFAULT, buildMapping, checkManual, effectiveSignal, findManual, findSignal, followUnit, normalizeMapping, overrideOf,
  parseCanId, putManual, removeManual, removeOverride, sameRef, setChannel, setOverrideField,
} from '../profile/mapping.js';
import { conversionFor, unitConversion } from '../profile/units.js';
import { canonical, clone, parseKey, signalKey } from '../model/screen.js';
import { clearDraft, loadDraft, saveDraft } from '../store.js';
import { ask, field, fmtValue, h, replace, segmented, switchRow } from '../ui.js';

const DRAFT_KEY = 'profile-advanced';
const SPEEDS = [125000, 250000, 500000, 1000000];

const refKey = (r) => signalKey(r.msg, r.ext, r.signal);
const refOfKey = (key) => {
  const p = parseKey(key);
  return p.kind === 'signal' ? { msg: p.msg, ext: p.ext, signal: p.name } : null;
};
const num = (text) => (String(text).trim() === '' ? NaN : Number(text));
const orderText = (o) => (o === 'intel' ? 'Intel' : 'Motorola');

export function createAdvanced(host, ctx, { onSaved }) {
  const { live, catalog, toast } = ctx;
  const st = {
    entry: null,      // the active profile, as GET /api/profiles lists it
    loaded: null,     // { id, profile, signals, base: mapping.json, baseCan }
    draft: null,      // { mapping, can }
    loading: false,
    error: '',
    open: null,       // 'ch:<channel>', 'ov:<key>' or 'own:<key>' / 'own:new'
    work: null,       // own signal being edited
    workError: '',
    pickKey: '',      // signal chosen in "Correct a signal"
    busy: false,
    saving: false,
  };
  const liveSpans = new Map();  // value key -> span showing the live value
  let catKeys = [];
  let catPg = null;

  const saveBar = h('div', { class: 'savebar', hidden: true });
  document.body.append(saveBar);

  const dirty = () => !!st.draft && !!st.loaded
    && canonical(st.draft) !== canonical({ mapping: st.loaded.base, can: st.loaded.baseCan });

  function keep() {
    if (dirty()) saveDraft(DRAFT_KEY, { id: st.loaded.id, base: canonical({ mapping: st.loaded.base, can: st.loaded.baseCan }), draft: st.draft });
    else clearDraft(DRAFT_KEY);
  }

  function edited() {
    keep();
    render();
  }

  // ---- loading -----------------------------------------------------------------------

  async function load() {
    const entry = st.entry;
    if (!entry || st.loading) return;
    st.loading = true;
    st.error = '';
    render();
    try {
      const [profile, mapping, signals] = await Promise.all([
        readJsonFile(entry.id, 'profile.json'), readJsonFile(entry.id, 'mapping.json'), readJsonFile(entry.id, 'signals.json'),
      ]);
      const base = normalizeMapping(mapping);
      const baseCan = { bitrate: 500000, bitrateMode: 'auto', ...(profile.can || {}) };
      st.loaded = { id: entry.id, profile, signals, base, baseCan };
      st.draft = { mapping: clone(base), can: clone(baseCan) };
      const stored = loadDraft(DRAFT_KEY);
      if (stored && stored.id === entry.id && stored.base === canonical({ mapping: base, can: baseCan })) {
        st.draft = stored.draft;
      } else if (stored) {
        clearDraft(DRAFT_KEY);
      }
    } catch (e) {
      st.error = e.message || String(e);
    } finally {
      st.loading = false;
      render();
    }
  }

  host.addEventListener('toggle', () => {
    if (host.open && !st.loaded && !st.loading) load();
  });

  // ---- live values -------------------------------------------------------------------

  const off = live.on(async (msg) => {
    if (msg.t !== 'live' || !host.open || !liveSpans.size) return;
    if (catPg !== msg.pg) {
      catPg = msg.pg;
      try {
        const cat = await catalog.get();
        catKeys = cat.values.map((v) => v.key);
      } catch (e) {
        catKeys = [];
      }
    }
    const values = msg.v || [];
    for (const [key, span] of liveSpans) {
      const i = catKeys.indexOf(key);
      const ch = channelById(key);
      const v = i >= 0 ? values[i] : null;
      const text = v === null || v === undefined ? '--' : `${fmtValue(v, ch ? ch.decimals : 2)}${ch && ch.unit ? ` ${ch.unit}` : ''}`;
      if (span.textContent !== text) span.textContent = text;
    }
  });

  // ---- pieces ------------------------------------------------------------------------

  function messageLabel(id, ext) {
    const m = (st.loaded.signals.messages || []).find((x) => x.id === id && !!x.ext === !!ext);
    return m ? `${m.name}, ${idText(id, ext)}` : idText(id, ext);
  }

  function mappingText(m) {
    if (!m) return 'Not shown';
    const own = findManual(st.draft.mapping, m) ? ' (own signal)' : '';
    return `${m.signal}${own} · ${messageLabel(m.msg, m.ext)}`;
  }

  // A <select> of every signal of the profile; suggestions for `channel` first.
  function signalSelect(selectedKey, channel, onpick) {
    const sel = h('select', { 'aria-label': 'Signal' }, h('option', { value: '' }, channel ? 'Not shown' : 'Choose a signal…'));
    const used = new Set();
    if (channel) {
      const sugg = candidatesFor(channel, st.loaded.signals, null);
      if (sugg.length) {
        sel.append(h('optgroup', { label: 'Suggested' }, sugg.map((c) => {
          const key = refKey(c);
          used.add(key);
          return h('option', { value: key }, `${c.signal} (${c.msgName})${c.convert ? ` · from ${c.convert.from}` : ''}`);
        })));
      }
    }
    const own = st.draft.mapping.manual;
    if (own.length && channel) {
      sel.append(h('optgroup', { label: 'Your own signals' }, own.map((s) => h('option', { value: refKey(s) }, `${s.signal} (${idText(s.msg, s.ext)})`))));
    }
    for (const m of st.loaded.signals.messages || []) {
      sel.append(h('optgroup', { label: `${m.name} (${idText(m.id, m.ext)})` }, m.signals.map((s) => {
        const key = signalKey(m.id, m.ext, s.name);
        return h('option', { value: key }, `${s.name}${s.unit ? ` [${s.unit}]` : ''}`);
      })));
    }
    sel.value = selectedKey || '';
    if (sel.value !== (selectedKey || '')) sel.value = '';
    sel.addEventListener('change', () => onpick(sel.value));
    return sel;
  }

  function numberInput(value, onchange, props = {}) {
    const input = h('input', { type: 'text', inputMode: 'decimal', value: value ?? '', autocomplete: 'off', ...props });
    input.addEventListener('change', () => onchange(input.value, input));
    return input;
  }

  function invalid(input, message) {
    input.setAttribute('aria-invalid', 'true');
    toast(message, 'bad', 5000);
  }

  // ---- channels ----------------------------------------------------------------------

  function channelEditor(ch) {
    const m = st.draft.mapping.channels[ch.id] || null;
    const sel = signalSelect(m ? refKey(m) : '', ch, (key) => {
      if (!key) setChannel(st.draft.mapping, st.loaded.signals, ch.id, null);
      else setChannel(st.draft.mapping, st.loaded.signals, ch.id, refOfKey(key), { auto: false });
      edited();
    });
    const parts = [field('Signal', sel)];
    if (m) {
      const e = effectiveSignal(st.loaded.signals, st.draft.mapping, m);
      const unit = e ? (e.sig.unit || '') : '';
      const conv = unitConversion(unit, ch.quantity);
      let note;
      if (!e) note = 'This signal is not in the DBC any more: the value shows "--".';
      else if (!unit) note = `The DBC gives no unit. Check that the value is in ${ch.unit || 'the unit the channel expects'}.`;
      else if (!conv.ok) note = `The DBC gives "${unit}", which is not a unit of this channel. Set the conversion yourself.`;
      else if (conv.note === 'unknown') note = `The DBC gives "${unit}", a unit this page does not know. Check the value, and set the conversion if needed.`;
      else if (m.convert) note = `The DBC gives ${unit}; shown in ${ch.unit || 'the channel unit'}.`;
      else if (conv.note === 'converted') note = `The DBC gives ${unit}, but the value is not converted to ${ch.unit}.`;
      else note = `The DBC gives ${unit}: no conversion needed.`;
      const derived = e && conv.ok ? conversionFor(unit, ch) : null;
      const c = m.convert || { scale: 1, offset: 0 };
      const setConv = (scale, offset) => {
        const cm = st.draft.mapping.channels[ch.id];
        cm.convert = scale === 1 && offset === 0 ? null : { from: unit, to: ch.unit, scale, offset };
        cm.auto = false;  // a new DBC keeps a conversion set by hand
        edited();
      };
      const scale = numberInput(c.scale, (t, input) => {
        const v = num(t);
        if (!Number.isFinite(v) || v === 0) return invalid(input, 'The factor must be a number other than 0.');
        setConv(v, (st.draft.mapping.channels[ch.id].convert || { offset: 0 }).offset);
      }, { 'aria-label': 'Conversion factor' });
      const offset = numberInput(c.offset, (t, input) => {
        const v = num(t);
        if (!Number.isFinite(v)) return invalid(input, 'The offset must be a number.');
        setConv((st.draft.mapping.channels[ch.id].convert || { scale: 1 }).scale, v);
      }, { 'aria-label': 'Conversion offset' });
      parts.push(
        h('p', { class: 'small muted' }, note),
        derived && canonical(derived) !== canonical(m.convert) ? h('button', {
          class: 'small', onclick: () => { st.draft.mapping.channels[ch.id].convert = derived; edited(); },
        }, `Convert from ${unit} to ${ch.unit}`) : null,
        h('div', { class: 'grid2' }, field('Conversion: × factor', scale), field('+ offset', offset)),
        h('p', { class: 'small muted' }, 'The dashboard shows: DBC value × factor + offset. A factor of 1 and offset of 0 is no conversion.'));
    }
    parts.push(h('div', { class: 'row' },
      h('button', {
        class: 'small',
        onclick: () => {
          const r = autoMap(st.loaded.signals, { only: [ch.id] });
          if (!r.found.length) {
            toast(`No signal of this profile looks like ${ch.label}.`, 'info');
            return;
          }
          setChannel(st.draft.mapping, st.loaded.signals, ch.id, r.found[0], { auto: true, convert: r.found[0].convert });
          edited();
        },
      }, 'Choose automatically')));
    return h('div', { class: 'edit stack' }, parts);
  }

  function renderChannels() {
    return h('div', { class: 'list' }, CHANNELS.map((ch) => {
      const m = st.draft.mapping.channels[ch.id] || null;
      const base = st.loaded.base.channels[ch.id] || null;
      const changed = canonical(m) !== canonical(base);
      const isOpen = st.open === `ch:${ch.id}`;
      const span = h('span', { class: 'mono small' }, '--');
      if (m) liveSpans.set(ch.id, span);
      return h('div', { class: `item${m ? '' : ' off'}` },
        h('div', { class: 'row' },
          h('button', {
            class: 'ghost grow', style: { textAlign: 'left', padding: '4px 0' }, 'aria-expanded': String(isOpen),
            onclick: () => { st.open = isOpen ? null : `ch:${ch.id}`; render(); },
          },
          h('div', { class: 'title' }, ch.label, ch.unit ? h('span', { class: 'muted small' }, ` ${ch.unit}`) : null,
            m && m.auto === false ? h('span', { class: 'badge' }, 'by hand') : null,
            m && m.convert ? h('span', { class: 'badge' }, `from ${m.convert.from || '?'}`) : null,
            changed ? h('span', { class: 'badge warn' }, 'changed') : null),
          h('div', { class: 'sub' }, mappingText(m))),
          m ? span : null),
        isOpen ? channelEditor(ch) : null);
    }));
  }

  // ---- corrections -------------------------------------------------------------------

  const FIELDS = [
    ['start', 'Start bit'], ['len', 'Length (bits)'], ['order', 'Byte order'], ['signed', 'Signed'],
    ['factor', 'Factor'], ['offset', 'Offset'], ['unit', 'Unit'],
  ];

  function correctionEditor(ref) {
    const found = findSignal(st.loaded.signals, ref);
    if (!found) {
      return h('div', { class: 'edit stack' },
        h('p', { class: 'small muted' }, 'This signal is not in the DBC any more, so the correction does nothing.'),
        h('button', { class: 'danger small', onclick: () => { removeOverride(st.draft.mapping, ref); st.open = null; edited(); } }, 'Remove the correction'));
    }
    const orig = found.sig;
    const ov = overrideOf(st.draft.mapping, ref);
    const set = (ov && ov.set) || {};
    const e = effectiveSignal(st.loaded.signals, st.draft.mapping, ref);
    // A new unit: the channels that show this signal convert from it.
    const unitFollows = () => {
      const chs = followUnit(st.draft.mapping, st.loaded.signals, ref);
      if (chs.length) toast(`${chs.map((c) => channelById(c).label).join(', ')}: the conversion follows the new unit.`, 'info');
    };
    const apply = (f, v) => {
      setOverrideField(st.draft.mapping, ref, f, v === orig[f] ? undefined : v);
      if (f === 'unit') unitFollows();
      edited();
    };
    const reset = (f) => h('button', {
      class: 'ghost small',
      onclick: () => {
        setOverrideField(st.draft.mapping, ref, f, undefined);
        if (f === 'unit') unitFollows();
        edited();
      },
    }, 'Reset');
    const origLine = (text, f) => h('div', { class: 'orig row between' },
      h('span', null, `DBC: ${text}`), f in set ? reset(f) : null);

    const rows = [];
    // Message: moving a signal to another CAN ID.
    const idIn = h('input', { type: 'text', value: idText(e.msg, e.ext), autocomplete: 'off', spellcheck: false, 'aria-label': 'CAN ID' });
    const extIn = h('input', { type: 'checkbox', role: 'switch', checked: e.ext });
    const applyId = () => {
      const id = parseCanId(idIn.value);
      const ext = extIn.checked;
      if (!Number.isInteger(id) || id < 0 || id > (ext ? 0x1fffffff : 0x7ff)) {
        invalid(idIn, ext ? 'An extended CAN ID is 0 to 0x1FFFFFFF.' : 'A standard CAN ID is 0 to 0x7FF (tick "extended" for a longer one).');
        return;
      }
      if (id === ref.msg && ext === !!ref.ext) setOverrideField(st.draft.mapping, ref, 'msg', undefined);
      else {
        setOverrideField(st.draft.mapping, ref, 'msg', id);
        setOverrideField(st.draft.mapping, ref, 'ext', ext);
      }
      edited();
    };
    idIn.addEventListener('change', applyId);
    extIn.addEventListener('change', applyId);
    rows.push(h('div', { style: { gridColumn: '1 / -1' } },
      h('label', { class: 'field' }, h('span', null, 'CAN ID'), idIn),
      h('label', { class: 'switch small' }, h('span', { class: 'grow small muted' }, 'Extended (29-bit) ID'), extIn),
      origLine(idText(ref.msg, ref.ext), 'msg')));

    for (const [f, label] of FIELDS) {
      let input;
      if (f === 'order') {
        input = h('select', { 'aria-label': label },
          h('option', { value: 'intel' }, orderText('intel')), h('option', { value: 'motorola' }, orderText('motorola')));
        input.value = e.sig.order;
        input.addEventListener('change', () => apply('order', input.value));
      } else if (f === 'signed') {
        input = h('select', { 'aria-label': label }, h('option', { value: '0' }, 'Unsigned'), h('option', { value: '1' }, 'Signed'));
        input.value = e.sig.signed ? '1' : '0';
        input.addEventListener('change', () => apply('signed', input.value === '1'));
      } else if (f === 'unit') {
        input = h('input', { type: 'text', value: e.sig.unit || '', autocomplete: 'off', 'aria-label': label });
        input.addEventListener('change', () => apply('unit', input.value.trim()));
      } else {
        input = numberInput(e.sig[f], (t, el) => {
          const v = num(t);
          if (f === 'start' && !(Number.isInteger(v) && v >= 0 && v <= 63)) return invalid(el, 'The start bit is 0 to 63.');
          if (f === 'len' && !(Number.isInteger(v) && v >= 1 && v <= 64)) return invalid(el, 'The length is 1 to 64 bits.');
          if (f === 'factor' && !(Number.isFinite(v) && v !== 0)) return invalid(el, 'The factor must be a number other than 0.');
          if (f === 'offset' && !Number.isFinite(v)) return invalid(el, 'The offset must be a number.');
          return apply(f, v);
        }, { 'aria-label': label });
      }
      let shown = orig[f];
      if (f === 'order') shown = orderText(orig.order);
      else if (f === 'signed') shown = orig.signed ? 'signed' : 'unsigned';
      else if (f === 'unit') shown = orig.unit ? orig.unit : '(none)';
      rows.push(h('div', null, h('label', { class: 'field' }, h('span', null, label), input), origLine(String(shown), f)));
    }
    return h('div', { class: 'edit stack' },
      h('div', { class: 'grid2' }, rows),
      ov ? h('div', { class: 'row' }, h('button', {
        class: 'danger small',
        onclick: () => {
          const unitWas = 'unit' in (ov.set || {});
          removeOverride(st.draft.mapping, ref);
          if (unitWas) unitFollows();
          edited();
        },
      }, 'Reset everything to the DBC')) : null);
  }

  function renderCorrections() {
    const m = st.draft.mapping;
    const refs = m.overrides.map((o) => ({ msg: o.msg, ext: !!o.ext, signal: o.signal }));
    const pickRef = st.pickKey ? refOfKey(st.pickKey) : null;
    if (pickRef && !refs.some((r) => sameRef(r, pickRef))) refs.push(pickRef);
    const items = refs.map((ref) => {
      const key = refKey(ref);
      const ov = overrideOf(m, ref);
      const isOpen = st.open === `ov:${key}`;
      const fields = ov ? Object.keys(ov.set).filter((f) => f !== 'ext').map((f) => (f === 'msg' ? 'CAN ID' : f)).join(', ') : 'no changes yet';
      const baseOv = overrideOf(st.loaded.base, ref);
      const changed = canonical(ov) !== canonical(baseOv);
      return h('div', { class: 'item' },
        h('div', { class: 'row' }, h('button', {
          class: 'ghost grow', style: { textAlign: 'left', padding: '4px 0' }, 'aria-expanded': String(isOpen),
          onclick: () => { st.open = isOpen ? null : `ov:${key}`; render(); },
        },
        h('div', { class: 'title' }, ref.signal, changed ? h('span', { class: 'badge warn' }, 'changed') : null),
        h('div', { class: 'sub' }, `${messageLabel(ref.msg, ref.ext)} · ${fields}`))),
        isOpen ? correctionEditor(ref) : null);
    });
    const picker = signalSelect('', null, (key) => {
      st.pickKey = key;
      st.open = key ? `ov:${key}` : null;
      render();
    });
    return h('div', { class: 'stack' },
      h('p', { class: 'small muted' }, 'When the DBC is wrong for your ECU, correct the signal here instead of editing the file. Each field shows what the DBC says; Reset goes back to it. A new version of the DBC keeps your corrections.'),
      items.length ? h('div', { class: 'list' }, items) : null,
      field('Correct a signal', picker));
  }

  // ---- own signals -------------------------------------------------------------------

  function startOwn(s) {
    const src = s || { msg: 0, ext: false, signal: '', dlc: 8, def: { ...MANUAL_DEFAULT } };
    st.work = {
      replacing: s ? { msg: s.msg, ext: s.ext, signal: s.signal } : null,
      signal: src.signal, id: s ? idText(src.msg, src.ext) : '', ext: !!src.ext, dlc: String(src.dlc ?? 8),
      start: String(src.def.start), len: String(src.def.len), order: src.def.order || 'intel', signed: !!src.def.signed,
      factor: String(src.def.factor ?? 1), offset: String(src.def.offset ?? 0), unit: src.def.unit || '',
    };
    st.workError = '';
    st.open = s ? `own:${refKey(s)}` : 'own:new';
    render();
  }

  function ownEditor() {
    const w = st.work;
    const text = (k, label, props = {}) => {
      const input = h('input', { type: 'text', value: w[k], autocomplete: 'off', spellcheck: false, ...props });
      input.addEventListener('input', () => { w[k] = input.value; });
      return field(label, input);
    };
    const order = h('select', null, h('option', { value: 'intel' }, orderText('intel')), h('option', { value: 'motorola' }, orderText('motorola')));
    order.value = w.order;
    order.addEventListener('change', () => { w.order = order.value; });
    const signed = h('select', null, h('option', { value: '0' }, 'Unsigned'), h('option', { value: '1' }, 'Signed'));
    signed.value = w.signed ? '1' : '0';
    signed.addEventListener('change', () => { w.signed = signed.value === '1'; });
    const save = () => {
      const s = {
        signal: w.signal.trim(), msg: parseCanId(w.id), ext: w.ext, dlc: num(w.dlc),
        def: {
          start: num(w.start), len: num(w.len), order: w.order, signed: w.signed, type: 'int',
          factor: num(w.factor), offset: num(w.offset), unit: w.unit.trim(),
        },
      };
      const why = checkManual(s, st.loaded.signals, st.draft.mapping, w.replacing);
      if (why) {
        st.workError = why;
        render();
        return;
      }
      putManual(st.draft.mapping, s, w.replacing);
      st.work = null;
      st.open = null;
      edited();
    };
    return h('div', { class: 'edit stack' },
      h('div', { class: 'grid2' },
        text('signal', 'Name', { placeholder: 'Boost' }),
        text('id', 'CAN ID', { placeholder: '0x5F0' }),
        h('label', { class: 'switch' }, h('span', { class: 'grow small muted' }, 'Extended (29-bit) ID'),
          h('input', { type: 'checkbox', role: 'switch', checked: w.ext, onchange: (ev) => { w.ext = ev.target.checked; } })),
        text('dlc', 'Message length (bytes)', { inputMode: 'numeric' }),
        text('start', 'Start bit', { inputMode: 'numeric' }),
        text('len', 'Length (bits)', { inputMode: 'numeric' }),
        field('Byte order', order),
        field('Sign', signed),
        text('factor', 'Factor', { inputMode: 'decimal' }),
        text('offset', 'Offset', { inputMode: 'decimal' }),
        text('unit', 'Unit', { placeholder: 'kPa' })),
      h('p', { class: 'small muted' }, 'Start bit as in a DBC: for Intel the lowest bit, for Motorola the highest. Value = raw × factor + offset.'),
      st.workError ? h('p', { class: 'small', style: { color: 'var(--danger)' } }, st.workError) : null,
      h('div', { class: 'row' },
        h('button', { class: 'primary small', onclick: save }, w.replacing ? 'Apply' : 'Add the signal'),
        h('button', { class: 'small', onclick: () => { st.work = null; st.open = null; render(); } }, 'Cancel'),
        w.replacing ? h('button', {
          class: 'danger small',
          onclick: () => { removeManual(st.draft.mapping, w.replacing); st.work = null; st.open = null; edited(); },
        }, 'Remove') : null));
  }

  function renderOwn() {
    const list = st.draft.mapping.manual;
    const items = list.map((s) => {
      const key = refKey(s);
      const isOpen = st.open === `own:${key}` && st.work;
      const d = s.def;
      return h('div', { class: 'item' },
        h('div', { class: 'row' }, h('button', {
          class: 'ghost grow', style: { textAlign: 'left', padding: '4px 0' }, 'aria-expanded': String(!!isOpen),
          onclick: () => (isOpen ? (st.work = null, st.open = null, render()) : startOwn(s)),
        },
        h('div', { class: 'title' }, s.signal),
        h('div', { class: 'sub' }, `${idText(s.msg, s.ext)} · bit ${d.start}, ${d.len} bits, ${d.order === 'intel' ? 'Intel' : 'Motorola'}${d.signed ? ', signed' : ''} · × ${d.factor} + ${d.offset}${d.unit ? ` ${d.unit}` : ''}`))),
        isOpen ? ownEditor() : null);
    });
    if (st.open === 'own:new' && st.work) items.push(h('div', { class: 'item' }, h('div', { class: 'title' }, 'New signal'), ownEditor()));
    return h('div', { class: 'stack' },
      h('p', { class: 'small muted' }, 'Signals the DBC does not have, or all signals of an ECU without a DBC. Choose them for a channel above, or add them to the screen on the Display tab after saving.'),
      items.length ? h('div', { class: 'list' }, items) : null,
      st.open === 'own:new' ? null : h('button', { class: 'small', onclick: () => startOwn(null) }, 'Add a signal'));
  }

  // ---- CAN speed and the rest --------------------------------------------------------

  function renderCan() {
    const c = st.draft.can;
    const cur = c.bitrateMode === 'fixed' ? c.bitrate : 'auto';
    return h('div', { class: 'stack' },
      segmented([{ value: 'auto', label: 'Auto' }, ...SPEEDS.map((s) => ({ value: s, label: String(s / 1000) }))], cur, (v) => {
        st.draft.can = v === 'auto' ? { ...c, bitrateMode: 'auto' } : { ...c, bitrate: v, bitrateMode: 'fixed' };
        edited();
      }),
      h('p', { class: 'small muted' }, cur === 'auto'
        ? `Auto: the dashboard finds the speed of the bus itself, starting with ${c.bitrate / 1000} kbit/s.`
        : `Only ${cur / 1000} kbit/s. Choose this when you know the speed of the ECU's CAN bus.`));
  }

  async function remapAll() {
    const ok = await ask({
      title: 'Map all channels again?',
      body: 'Every channel gets the signal the page finds best, using the CAN data on the bus now. Your own choices for channels are replaced; corrections and own signals stay. Nothing changes on the dashboard until you save.',
      ok: 'Map again',
    });
    if (!ok) return;
    const frames = await liveFrames();
    const r = autoMap(st.loaded.signals, { frames });
    const base = { ...st.draft.mapping, channels: {}, snapshot: {} };
    st.draft.mapping = buildMapping(st.loaded.signals, r.channels, { auto: true, base });
    edited();
    toast(`${summarize(r).headline}.${r.live ? '' : ' There was no CAN data, so the names decided.'} Save to use it.`, 'info', 7000);
  }

  // ---- save --------------------------------------------------------------------------

  async function save() {
    if (st.saving || !dirty()) return;
    st.saving = true;
    renderSaveBar();
    try {
      const files = { 'mapping.json': st.draft.mapping };
      if (canonical(st.draft.can) !== canonical(st.loaded.baseCan)) {
        files['profile.json'] = { ...st.loaded.profile, can: st.draft.can, updatedAt: nowIso() };
      }
      const res = await storeProfile(st.loaded.id, files);
      clearDraft(DRAFT_KEY);
      st.loaded = null;
      st.draft = null;
      st.open = null;
      await catalog.get(true).catch(() => null);
      const notes = [...(res.warnings || [])];
      if (res.loaded && res.loaded.problem) notes.push(res.loaded.problem);
      toast(notes.length ? `Saved. Note: ${notes.join(' ')}` : 'Saved. The dashboard uses it now.', notes.length ? 'info' : 'ok', notes.length ? 9000 : 3000);
      if (onSaved) onSaved();
      await load();
    } catch (e) {
      toast(`Not saved: ${e.message}`, 'bad', 8000);
    } finally {
      st.saving = false;
      render();
    }
  }

  async function discardDraft() {
    const ok = await ask({ title: 'Discard your changes?', body: 'The dashboard keeps the profile as it is.', ok: 'Discard', danger: true });
    if (!ok) return;
    discard();
  }

  function discard() {
    clearDraft(DRAFT_KEY);
    if (st.loaded) st.draft = { mapping: clone(st.loaded.base), can: clone(st.loaded.baseCan) };
    st.open = null;
    st.work = null;
    st.pickKey = '';
    render();
  }

  function renderSaveBar() {
    const show = dirty();
    saveBar.hidden = !show;
    document.body.classList.toggle('has-savebar', show);
    if (!show) return;
    replace(saveBar,
      h('div', { class: 'grow' }, 'Unsaved changes to the profile'),
      h('button', { disabled: st.saving || st.busy, onclick: discardDraft }, 'Discard'),
      h('button', { class: 'primary', disabled: st.saving || st.busy, onclick: save }, st.saving ? 'Saving…' : 'Save'));
  }

  // ---- drawing -----------------------------------------------------------------------

  function render() {
    liveSpans.clear();
    const wasOpen = host.open;
    const title = st.entry ? `Advanced: ${st.entry.name}` : 'Advanced';
    let body;
    if (!st.entry) body = h('p', { class: 'muted' }, 'No active profile.');
    else if (st.loading) body = h('p', { class: 'muted' }, 'Loading the profile…');
    else if (st.error) {
      body = h('div', null, h('p', null, `The profile could not be read: ${st.error}`),
        h('button', { onclick: load }, 'Try again'));
    } else if (!st.loaded) body = h('p', { class: 'muted' }, 'Open to load.');
    else {
      body = h('div', { class: 'stack' },
        h('p', { class: 'small muted' }, 'Fine-tuning of the active profile. Changes take effect when you save.'),
        h('h3', null, 'Channels'),
        h('p', { class: 'small muted' }, 'Which signal the dashboard shows for each value. Tap a channel to choose another signal or set a conversion.'),
        renderChannels(),
        h('div', { class: 'row' }, h('button', { class: 'small', disabled: st.busy, onclick: remapAll }, 'Map all channels again')),
        h('h3', null, 'Corrections'),
        renderCorrections(),
        h('h3', null, 'Your own signals'),
        renderOwn(),
        h('h3', null, 'CAN speed (kbit/s)'),
        renderCan());
    }
    replace(host, h('summary', null, title), body);
    host.open = wasOpen;
    renderSaveBar();
  }

  render();

  return {
    setProfile(entry) {
      const changed = !st.entry || !entry || st.entry.id !== entry.id;
      st.entry = entry;
      if (changed) {
        st.loaded = null;
        st.draft = null;
        st.open = null;
        st.work = null;
        st.pickKey = '';
      }
      if (entry && host.open && !st.loaded) load();
      else render();
    },
    setBusy(busy) {
      if (st.busy === busy) return;
      st.busy = busy;
      renderSaveBar();
    },
    isDirty: dirty,
    discard,
    // The profile's files changed on the dashboard (a new DBC): drop the draft, read again.
    reload() {
      clearDraft(DRAFT_KEY);
      st.loaded = null;
      st.draft = null;
      st.open = null;
      st.work = null;
      st.pickKey = '';
      if (st.entry && host.open) load();
      else render();
    },
    destroy() {
      off();
      saveBar.remove();
      document.body.classList.remove('has-savebar');
    },
  };
}
