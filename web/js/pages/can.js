// CAN sniffer: the last frame of every CAN ID on the bus, with its rate, and the signals
// of that message decoded with the profile (its DBC, corrections and own signals). Bytes that changed since the
// previous look light up for a moment.

import { api } from '../api.js';
import { frameKey, idText } from '../dbc/can_id.js';
import { decodeSignal, extractBits, hexToBytes, isSelected } from '../dbc/decode.js';
import { bitNames } from '../model/screen.js';
import { loadSignals } from '../model/signals.js';
import { h, kvRows, replace, switchRow } from '../ui.js';

const POLL_MS = 300;
const STALE_MS = 2000;   // no frame for this long: shown dimmed
const CHANGED_MS = 1000; // how long a changed byte stays lit

// At most three decimals, without trailing zeros: 85.3, 14.65, 2000.
export function numText(v) {
  return Number.isFinite(v) ? String(Number(v.toFixed(3))) : '--';
}

// Decoded signals of one frame: [{ name, value, unit, text }]. `text` names the active
// bits of a bit mask or the value-table entry, when the DBC has them. `value` is null for a
// float that is not a number.
export function decodeFrame(message, bytes, dlc) {
  if (!message) return [];
  const out = [];
  for (const sig of message.signals || []) {
    if (!isSelected(bytes, dlc, message, sig)) continue;
    const value = decodeSignal(bytes, dlc, sig);
    if (value === null) {
      if (extractBits(bytes, dlc, sig) !== null) out.push({ name: sig.name, value, unit: sig.unit || '', text: '' });
      continue;
    }
    // Value tables and bit names in a DBC refer to the raw value, before factor and offset.
    const raw = sig.factor ? Math.round((value - sig.offset) / sig.factor) : value;
    let text = '';
    if (sig.values && sig.values[String(raw)] !== undefined) text = sig.values[String(raw)];
    const names = bitNames(sig);
    if (Object.keys(names).length && raw >= 0) {
      const on = Object.keys(names).map(Number).filter((b) => Math.floor(raw / 2 ** b) % 2 === 1);
      text = on.length ? on.map((b) => names[b]).join(', ') : 'none';
    }
    out.push({ name: sig.name, value, unit: sig.unit || '', text });
  }
  return out;
}

// With hundreds of IDs, a few times a second, most of the page stays as it is: only what differs is written.
function setText(el, text) {
  if (el.textContent !== text) el.textContent = text;
}

function setClass(el, name) {
  if (el.className !== name) el.className = name;
}

export async function mount(view, ctx) {
  const { toast } = ctx;
  let paused = false;
  let filter = '';
  let unknownOnly = false;
  let timer = null;
  let last = null;
  const open = new Set();        // ids with their signals shown
  const prev = new Map();        // id -> { bytes, changedAt: [ms per byte] }
  const rows = new Map();        // id -> its row on the page, kept: only the texts change

  const head = h('section', { class: 'card' });
  const list = h('section', { class: 'card' });
  replace(view, head, list);

  let messages = new Map();
  let pg = null;  // the profile they are of
  async function readSignals(again) {
    const cat = await ctx.catalog.get(again);
    const signals = await loadSignals(cat);
    messages = new Map((signals.messages || []).map((m) => [frameKey(m.id, m.ext), m]));
    pg = cat.pg;
    rows.clear();
  }
  await readSignals(false);

  const pauseBtn = h('button', { class: 'small', onclick: () => { paused = !paused; pauseBtn.textContent = paused ? 'Resume' : 'Pause'; if (!paused) poll(); } }, 'Pause');
  const resetBtn = h('button', {
    class: 'small',
    onclick: async () => {
      try {
        await api('POST', '/api/frames/reset');
        prev.clear();
        rows.clear();
        toast('Counters cleared.', 'ok');
        poll();
      } catch (e) {
        toast(e.message, 'bad');
      }
    },
  }, 'Clear counters');
  const search = h('input', {
    type: 'search', placeholder: 'Filter: ID or name (e.g. 300, ME1_5, CLT)', 'aria-label': 'Filter',
    oninput: () => { filter = search.value.trim().toLowerCase(); draw(); },
  });
  const summary = h('div', { class: 'small muted' }, 'Waiting for the dashboard…');
  replace(head,
    h('div', { class: 'row' }, h('h2', { class: 'grow' }, 'CAN sniffer'), pauseBtn, resetBtn),
    h('p', { class: 'small muted' }, 'Every CAN ID on the bus, with the bytes of its latest message and how often it comes. Tap a row for its signals, decoded with the profile. Bytes that change light up: press the throttle, and you see which ID carries it. The dashboard only listens: it never sends on the bus.'),
    search,
    switchRow('Only IDs that are not in the DBC', unknownOnly, (on) => { unknownOnly = on; draw(); }),
    summary);

  function matches(f, message) {
    if (unknownOnly && message) return false;
    if (!filter) return true;
    const hex = f.id.toString(16).toLowerCase();
    const f2 = filter.replace(/^0x/, '');
    if (hex.includes(f2) || String(f.id) === filter) return true;
    if (message && message.name.toLowerCase().includes(filter)) return true;
    return !!message && message.signals.some((s) => s.name.toLowerCase().includes(filter));
  }

  // The row of one ID. It stays the same element while the list is shown, so a click that falls
  // in two updates still lands on it.
  function rowOf(key, f, message) {
    let row = rows.get(key);
    if (row) return row;
    const rate = h('span', { class: 'frate small muted' });
    const button = h('button', {
      class: 'frame-row',
      onclick: () => { if (open.has(key)) open.delete(key); else open.add(key); draw(); },
    },
    h('span', { class: 'fid mono' }, idText(f.id, f.ext)),
    h('span', { class: 'fname' }, message ? message.name : h('span', { class: 'muted' }, 'unknown')),
    rate);
    const bytes = h('span', { class: 'bytes mono' });
    const count = h('span', { class: 'small muted' });
    const signalsHost = h('div');
    row = { el: h('div', null, button, h('div', { class: 'frame-data' }, bytes, count), signalsHost), button, rate, bytes, count, signalsHost };
    rows.set(key, row);
    return row;
  }

  function updateRow(row, key, f, message) {
    const bytes = hexToBytes(f.data);
    const isOpen = open.has(key);
    const stale = f.age > STALE_MS;
    const p = prev.get(key);
    const now = performance.now();
    setClass(row.el, `item frame${stale ? ' stale' : ''}`);
    if (row.isOpen !== isOpen) row.button.setAttribute('aria-expanded', String(isOpen));
    setText(row.rate, stale ? `${Math.round(f.age / 1000)} s ago` : `${Number(f.hz).toFixed(f.hz < 10 ? 1 : 0)}/s`);
    if (row.bytes.childElementCount !== bytes.length) replace(row.bytes, Array.from(bytes, () => h('span')));
    [...row.bytes.children].forEach((el, i) => {
      setClass(el, p && now - p.changedAt[i] < CHANGED_MS ? 'byte changed' : 'byte');
      setText(el, bytes[i].toString(16).toUpperCase().padStart(2, '0'));
    });
    setText(row.count, `${f.n} received`);
    if (isOpen || row.isOpen) replace(row.signalsHost, isOpen ? signalsView(message, bytes, f.dlc) : null);
    row.isOpen = isOpen;
  }

  const listHost = h('div', { class: 'list' });
  const empty = h('p', { class: 'muted' });
  replace(list, listHost, empty);

  function draw() {
    if (!last) return;
    const shown = [];
    for (const f of last.frames) {
      const key = frameKey(f.id, f.ext);
      const message = messages.get(key);
      if (!matches(f, message)) continue;
      const row = rowOf(key, f, message);
      updateRow(row, key, f, message);
      shown.push(row.el);
    }
    const now = [...listHost.children];
    if (now.length !== shown.length || shown.some((el, i) => el !== now[i])) replace(listHost, shown);
    listHost.hidden = !shown.length;
    empty.hidden = !!shown.length;
    empty.textContent = last.frames.length ? 'No ID matches the filter.' : 'No CAN frames yet. Is the dashboard connected to the car, with the ignition on? The CAN pill at the top shows the bus state.';
    const known = last.frames.filter((f) => messages.has(frameKey(f.id, f.ext))).length;
    summary.textContent = `${last.ids} ID${last.ids === 1 ? '' : 's'} on the bus (${known} in the DBC)`
      + (last.untracked ? ` · more IDs than the dashboard can keep apart: ${last.untracked} messages of the others are not shown. Clear counters to begin again` : '')
      + (paused ? ' · paused' : '');
  }

  function signalsView(message, bytes, dlc) {
    if (!message) return h('p', { class: 'small muted frame-signals' }, 'The profile has no signals in this ID.');
    const rows = decodeFrame(message, bytes, dlc);
    if (!rows.length) return h('p', { class: 'small muted frame-signals' }, 'No signal fits in this frame.');
    return h('dl', { class: 'kv frame-signals' }, kvRows(rows.map((r) => [r.name, [
      h('span', { class: 'mono' }, `${numText(r.value)}${r.unit ? ` ${r.unit}` : ''}`),
      r.text ? h('span', { class: 'small muted' }, ` ${r.text}`) : null,
    ]])));
  }

  function remember(frames) {
    const now = performance.now();
    for (const f of frames) {
      const key = frameKey(f.id, f.ext);
      const bytes = hexToBytes(f.data);
      const p = prev.get(key);
      if (!p) {
        prev.set(key, { bytes, changedAt: new Array(bytes.length).fill(-Infinity) });
        continue;
      }
      for (let i = 0; i < bytes.length; i++) {
        if (p.bytes[i] !== bytes[i]) p.changedAt[i] = now;
      }
      p.bytes = bytes;
    }
  }

  async function poll() {
    clearTimeout(timer);
    if (paused) return;
    if (document.hidden) {
      timer = setTimeout(poll, 1000);
      return;
    }
    try {
      const data = await api('GET', '/api/frames');
      remember(data.frames);
      last = data;
      draw();
      listHost.classList.remove('old');
    } catch (e) {
      listHost.classList.add('old');
      summary.textContent = `No answer from the dashboard (${e.message}).`;
    }
    if (!paused) timer = setTimeout(poll, POLL_MS);
  }

  // Another profile, or another version of it, chosen on another phone too.
  let reading = false;
  const off = ctx.live.on(async (msg) => {
    if (msg.t !== 'live' || msg.pg === undefined || msg.pg === pg || reading) return;
    reading = true;
    try {
      await readSignals(true);
      draw();
    } catch (e) {
      // with the next message
    } finally {
      reading = false;
    }
  });

  poll();
  return () => { off(); paused = true; clearTimeout(timer); };
}
