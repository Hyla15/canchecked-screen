// Editing the screen configuration (display.json) in the browser. Pure functions, tested
// with node (test/js/screen_model.test.mjs). The rules mirror lib/dashcore/screen_config.
//
// A page in JSON: { layout, assign: "auto" | [key|""...], settings: {}, styles: ["gauge", ...],
//                   labelAligns: ["left", ...], saved: { id: {assign, settings, styles, labelAligns} } }
// "styles" (how each slot draws its value: "number", "gauge" or "both") and "labelAligns" (where
// the label of a number goes: "left", "center" or "right") are left out when every slot has the
// default, a number with its label in the middle, as the firmware writes them.

import { frameKey } from '../dbc/can_id.js';
import { ownNumber, shownDecimals } from '../profile/units.js';
import { normalizeStyle } from './gauge.js';
import { DEFAULT_LOOK } from './gauge_design.js';
import { normalizeAlign } from './label_align.js';
import { MOTION, ownEntry, unitChannel } from './own_values.js';
import { rulesWithPagesSwapped, rulesWithoutPage } from './page_rules.js';
import { shownUnit } from './shown_unit.js';

export const REFRESH_MS = [2000, 1000, 700, 500, 300, 200, 150, 100, 70, 50, 0];
export const REFRESH_MAX = REFRESH_MS.length - 1;
export const REFRESH_DEFAULT = 5;
export const MAX_PAGES = 8;

export const DEFAULT_THEME = {
  background: '#000000', value: '#FFFFFF', label: '#808080', unit: '#BDBDBD', bar: '#9C9C9C', needle: '#FF4A1C',
};

// A config's theme colours, the defaults filled in. A page that was opened from a file can have its own (`page`).
export function themeOf(cfg, page) {
  return { ...DEFAULT_THEME, ...((page && page.theme) || (cfg && cfg.theme) || {}) };
}

// The look of the gauges without one of their own, on every page or on `page`.
export const lookOf = (cfg, page) => (page && page.gaugeLook) || (cfg && cfg.gaugeLook) || DEFAULT_LOOK;

// The alarm for a signal that is gone while the engine runs ("signalLostAlert"): on unless it was
// turned off, and only that is stored.
export function signalLostAlert(cfg) {
  return cfg.signalLostAlert !== false;
}
export function setSignalLostAlert(cfg, on) {
  if (on) delete cfg.signalLostAlert;
  else cfg.signalLostAlert = false;
}

export function clone(v) {
  return v === undefined ? undefined : JSON.parse(JSON.stringify(v));
}

// Text that is the same for equal configs, whatever the key order.
export function canonical(v) {
  if (Array.isArray(v)) return `[${v.map(canonical).join(',')}]`;
  if (v && typeof v === 'object') {
    return `{${Object.keys(v).sort().map((k) => `${JSON.stringify(k)}:${canonical(v[k])}`).join(',')}}`;
  }
  return JSON.stringify(v);
}

export function sameConfig(a, b) {
  return canonical(a) === canonical(b);
}

export function clampRefresh(level) {
  const n = Math.round(Number(level));
  return Number.isFinite(n) ? Math.max(0, Math.min(REFRESH_MAX, n)) : REFRESH_DEFAULT;
}

// Dimming the screen while the display itself is too hot (dashcore/hot_dimmer.h), from GET /api/device.
export const HOT = { min: 50, max: 100, standard: 80 };

export function hotOf(device) {
  const hot = device?.hot || {};
  const limitC = Number.isInteger(hot.limitC) && hot.limitC >= HOT.min && hot.limitC <= HOT.max ? hot.limitC : HOT.standard;
  return { dim: hot.dim === true, limitC };
}

export function refreshText(level) {
  const ms = REFRESH_MS[clampRefresh(level)];
  if (ms === 0) return 'Every frame (30 to 60 times per second), no averaging';
  const perSecond = 1000 / ms;
  if (perSecond >= 1) {
    const n = perSecond >= 10 ? Math.round(perSecond) : Math.round(perSecond * 10) / 10;
    return `${n} ${n === 1 ? 'time' : 'times'} per second, averaged`;
  }
  return `Every ${ms / 1000} seconds, averaged`;
}

// Makes `id` the page's layout; the old layout's assignment and settings are kept in `saved`
// and come back when switching back (as PageConfig::switchLayout on the dashboard).
export function switchLayout(page, id) {
  if (page.layout === id) return page;
  const saved = { ...(page.saved || {}) };
  const now = { assign: page.assign ?? 'auto', settings: page.settings || {} };
  for (const choices of SLOT_CHOICES) choices.copy(page, now);
  saved[page.layout] = now;
  const next = saved[id] || { assign: 'auto', settings: {} };
  delete saved[id];
  page.layout = id;
  page.assign = next.assign ?? 'auto';
  page.settings = next.settings || {};
  for (const choices of SLOT_CHOICES) choices.copy(next, page);
  page.saved = saved;
  return page;
}

// A choice per slot of a page, in its list `key`. `normalize` gives the choice for what
// display.json says, and the default for nothing or for something unknown.
function slotChoices(key, normalize) {
  const none = normalize(undefined);
  const list = {
    // Without the defaults at the end (as the firmware writes it); null when nothing is left.
    trim(choices) {
      const out = (choices || []).map(normalize);
      while (out.length && out[out.length - 1] === none) out.pop();
      return out.length ? out : null;
    },
    store(page, choices) {
      const t = list.trim(choices);
      if (t) page[key] = t;
      else delete page[key];
    },
    copy: (from, to) => list.store(to, from[key]),
    of: (page, slot) => normalize((page[key] || [])[slot]),
    set(page, slot, choice) {
      const choices = (page[key] || []).slice();
      while (choices.length <= slot) choices.push(none);
      choices[slot] = choice;
      list.store(page, choices);
    },
    // Every one of the `slotCount` slots the same.
    setAll: (page, choice, slotCount) => list.store(page, new Array(slotCount).fill(choice)),
    // The choice that all `slotCount` slots share (only those that `counts(slot)`), or null when
    // they differ.
    common(page, slotCount, counts = () => true) {
      const found = new Set();
      for (let i = 0; i < slotCount; i++) if (counts(i)) found.add(list.of(page, i));
      return found.size === 1 ? [...found][0] : null;
    },
  };
  return list;
}

const styles = slotChoices('styles', normalizeStyle);
const labelAligns = slotChoices('labelAligns', normalizeAlign);
const SLOT_CHOICES = [styles, labelAligns];

// How a slot draws its value.
export const { trim: trimStyles, of: slotStyle, set: setSlotStyle, setAll: setAllStyles, common: commonStyle } = styles;
// Where the label of its number goes.
export const { of: slotAlign, set: setSlotAlign, setAll: setAllAligns, common: commonAlign } = labelAligns;

export function newPage(layoutId) {
  return { layout: layoutId, assign: 'auto', settings: {} };
}

export function addPage(cfg, layoutId) {
  if (cfg.pages.length >= MAX_PAGES) return false;
  cfg.pages.push(newPage(layoutId));
  return true;
}

export function removePage(cfg, index) {
  if (cfg.pages.length <= 1 || index < 0 || index >= cfg.pages.length) return false;
  cfg.pages.splice(index, 1);
  rulesWithoutPage(cfg, index);
  const active = cfg.activePage ?? 0;
  if (active > index) cfg.activePage = active - 1;
  else if (active === index) cfg.activePage = Math.min(index, cfg.pages.length - 1);
  return true;
}

// Moves page `index` one place up (dir -1) or down (+1); the shown page stays the same page.
export function movePage(cfg, index, dir) {
  const to = index + dir;
  if (!moveItem(cfg.pages, index, dir)) return false;
  rulesWithPagesSwapped(cfg, index, to);
  const active = cfg.activePage ?? 0;
  if (active === index) cfg.activePage = to;
  else if (active === to) cfg.activePage = index;
  return true;
}

export function moveItem(arr, index, dir) {
  const to = index + dir;
  if (index < 0 || index >= arr.length || to < 0 || to >= arr.length) return false;
  [arr[index], arr[to]] = [arr[to], arr[index]];
  return true;
}

export function indexOfValue(cfg, key) {
  return cfg.values.findIndex((v) => v.key === key);
}

// Adds a value to the list (or switches it on if it is there already).
export function addValue(cfg, key) {
  const i = indexOfValue(cfg, key);
  if (i >= 0) {
    delete cfg.values[i].enabled;
    return i;
  }
  cfg.values.push({ key });
  return cfg.values.length - 1;
}

export function removeValue(cfg, index) {
  if (index < 0 || index >= cfg.values.length) return false;
  cfg.values.splice(index, 1);
  return true;
}

export function setValueEnabled(cfg, index, on) {
  const v = cfg.values[index];
  if (!v) return;
  if (on) delete v.enabled;
  else v.enabled = false;
}

// What else a value can show (display.json "peak"): the highest or lowest since the start.
export const PEAKS = [
  { value: '', label: 'Nothing' },
  { value: 'max', label: 'The highest since the start' },
  { value: 'min', label: 'The lowest while the engine runs' },
];

// Sets a value override; empty text or -1 decimals removes it (the default applies). The ends of
// the gauge are typed in the unit the value is shown in.
export function setValueOverride(cfg, index, field, value) {
  const v = cfg.values[index];
  if (!v) return;
  if (field === 'decimals') {
    const d = Number(value);
    if (value === '' || value === null || !Number.isFinite(d) || d < 0) delete v.decimals;
    else v.decimals = Math.min(6, Math.round(d));
  } else if (field === 'gaugeMin' || field === 'gaugeMax') {
    const text = String(value ?? '').trim().replace(',', '.');
    const n = Number(text);
    if (!text || !Number.isFinite(n)) delete v[field];
    else v[field] = ownNumber(shownUnit(v.key, cfg), n);
  } else {
    const text = String(value ?? '').trim();
    if (text) v[field] = text;
    else delete v[field];
  }
}

// Automatic or manual assignment. Going manual starts from what the dashboard shows now
// (`currentKeys`, one key or "" per slot), so the screen does not change by itself.
export function setAuto(page, on, currentKeys) {
  page.assign = on ? 'auto' : padKeys(currentKeys, currentKeys.length);
}

export function setSlot(page, slot, key, slotCount, currentKeys) {
  const keys = Array.isArray(page.assign) ? padKeys(page.assign, slotCount) : padKeys(currentKeys, slotCount);
  keys[slot] = key || '';
  page.assign = keys;
}

function padKeys(keys, n) {
  const out = (keys || []).slice(0, n).map((k) => k || '');
  while (out.length < n) out.push('');
  return out;
}

// Value keys: "rpm" (channel), "768:RPM" (standard frame), "x419360254:Name" (extended), and those of
// own_values.js.
export function signalKey(id, ext, name) {
  return `${frameKey(id, ext)}:${name}`;
}

export function parseKey(key) {
  const m = /^(x?)(\d+):(.+)$/.exec(key || '');
  if (!m) return { kind: 'channel', id: key };
  return { kind: 'signal', ext: m[1] === 'x', msg: Number(m[2]), name: m[3] };
}

// Label, unit and decimals of a value: the dashboard's defaults (catalog or channel list)
// with the chosen unit and the overrides from the value list. `available`: the profile can decode it. `off`: it is
// switched off in the value list, so no page shows it.
export function valueDisplay(key, cfg, catalog) {
  const entry = ownEntry(key, cfg, catalog) || catalog?.values?.find((v) => v.key === key);
  const channel = catalog?.channels?.find((c) => c.id === key);
  const parsed = parseKey(key);
  const base = entry || channel || {
    label: parsed.kind === 'signal' ? parsed.name : key, unit: '', decimals: 0,
  };
  const ov = cfg?.values?.find((v) => v.key === key) || {};
  const chosen = shownUnit(key, cfg);
  const unit = chosen ? chosen.text : (base.unit || '');
  const decimals = chosen ? shownDecimals(unitChannel(key, cfg).id, chosen) : (base.decimals ?? 0);
  return {
    label: ov.label || base.label || key,
    unit: ov.unit !== undefined ? ov.unit : unit,
    decimals: Number.isFinite(ov.decimals) ? ov.decimals : decimals,
    available: entry ? entry.available : (channel ? !!channel.mapped : false),
    off: ov.enabled === false,
    peak: ov.peak || '',
  };
}

// The label above a number in a preview; the screen has the peak's number behind it.
export const labelWithPeak = ({ label, peak }) => (peak ? `${label} ${peak}` : label);

// The name of a value (from valueDisplay) that a page has and the choices of that page do not.
export function unofferedLabel({ label, off }) {
  return `${label} (${off ? 'off' : 'not'} in the value list)`;
}

// Values that can be added to the list: channels, signals and G-forces not in it yet. `signals` is
// signals.json or the effective layer (profile/mapping.js: own signals, `ref` per signal).
export function addableValues(cfg, catalog, signals) {
  const inList = new Set(cfg.values.map((v) => v.key));
  const out = [];
  for (const c of catalog?.channels || []) {
    if (!inList.has(c.id)) out.push({ key: c.id, label: c.label, group: c.mapped ? 'Channels' : 'Channels (not in this profile)' });
  }
  for (const m of MOTION) {
    if (!inList.has(m.key)) out.push({ key: m.key, label: `${m.label}: ${m.about}`, group: 'Sensor in the dashboard' });
  }
  for (const m of signals?.messages || []) {
    for (const s of m.signals || []) {
      const r = s.ref || { msg: m.id, ext: !!m.ext, signal: s.name };
      const key = signalKey(r.msg, r.ext, r.signal);
      if (inList.has(key)) continue;
      out.push({
        key, label: `${s.name} (${m.name || `0x${m.id.toString(16)}`})`,
        group: s.origin === 'manual' ? 'Your own signals' : 'Signals from the DBC',
      });
    }
  }
  return out;
}

// Readable name of a layout slot: "big" → "Main value", "small2" → "Small 2".
export function slotLabel(name, kind) {
  if (kind === 'big' || name === 'big') return 'Main value';
  const m = /^([a-zA-Z]+?)(\d+)$/.exec(name || '');
  const word = m ? m[1] : (name || 'Place');
  const text = word.charAt(0).toUpperCase() + word.slice(1);
  return m ? `${text} ${m[2]}` : text;
}

// Alerts per value (display.json values[].alerts), as lib/dashcore/screen_config.
export const MAX_ALERTS = 4;
export const MAX_ALERT_TEXT = 20; // bytes, as the firmware
export const MAX_ALERT_FOR_S = 60;
export const MAX_ALERT_SHOW_S = 600; // also for how long it stays at least
export const ALERT_SHOW_S = 10; // what "not as long as it lasts" starts with
const ENGINE_RUNS_RPM = 500; // above this the engine runs: what a condition on the RPM starts with
export const ALERT_STYLES = [
  { value: 'number', label: 'Number in colour' },
  { value: 'background', label: 'Background in colour' },
  { value: 'screen', label: 'Whole screen in colour' },
  { value: 'flash', label: 'Whole screen flashes' },
];

export function addAlert(cfg, index) {
  const v = cfg.values[index];
  if (!v) return false;
  v.alerts = v.alerts || [];
  if (v.alerts.length >= MAX_ALERTS) return false;
  // A new rule starts as the mildest style; red is the usual alarm colour.
  v.alerts.push({ when: 'above', limit: 0, style: 'number', color: '#FF0000' });
  return true;
}

export function removeAlert(cfg, index, rule) {
  const v = cfg.values[index];
  if (!v || !v.alerts || rule < 0 || rule >= v.alerts.length) return false;
  v.alerts.splice(rule, 1);
  if (!v.alerts.length) delete v.alerts;
  return true;
}

// A number as typed, with a point or a comma; NaN when it is not one.
function typedNumber(value) {
  const text = String(value ?? '').trim();
  return text ? Number(text.replace(',', '.')) : NaN;
}

// Limits are typed in the unit the value is shown in, and kept in the channel's own: another unit
// never changes when an alert goes off.
export function setAlert(cfg, index, rule, field, value) {
  const a = cfg.values[index]?.alerts?.[rule];
  if (!a) return false;
  if (field === 'limit') {
    const n = typedNumber(value);
    if (!Number.isFinite(n)) return false;
    a.limit = ownNumber(shownUnit(cfg.values[index].key, cfg), n);
  } else if (field === 'forS') {  // how long it must last; nothing or 0: it shows at once
    const n = String(value ?? '').trim() ? typedNumber(value) : 0;
    if (!(n >= 0 && n <= MAX_ALERT_FOR_S)) return false;
    if (Math.round(n * 1000)) a.forMs = Math.round(n * 1000);
    else delete a.forMs;
  } else if (field === 'keepS') {  // how long it stays at least, also when the value is back
    const n = String(value ?? '').trim() ? typedNumber(value) : 0;
    if (!(n >= 0 && n * 1000 <= (a.showMs || MAX_ALERT_SHOW_S * 1000))) return false;
    if (Math.round(n * 1000)) a.keepMs = Math.round(n * 1000);
    else delete a.keepMs;
  } else if (field === 'showS') {  // how long it shows at most; null: as long as it lasts
    const n = value === null ? 0 : typedNumber(value);
    if (value !== null && !(n >= 1 && n <= MAX_ALERT_SHOW_S && n * 1000 >= (a.keepMs || 0))) return false;
    if (n) a.showMs = Math.round(n * 1000);
    else delete a.showMs;
  } else if (field === 'otherPages') {  // also while a page without this value is up
    if (value) delete a.otherPages;
    else a.otherPages = false;
  } else if (field === 'when') {
    const when = ['above', 'below', 'bit'].includes(value) ? value : 'above';
    if (when === 'bit' && a.when !== 'bit') {
      a.bit = 0;
      delete a.limit;
    } else if (when !== 'bit' && a.when === 'bit') {
      a.limit = 0;
      delete a.bit;
    }
    a.when = when;
  } else if (field === 'bit') {
    const n = Number(value);
    if (!Number.isInteger(n) || n < 0 || n > 31) return false;
    a.bit = n;
  } else if (field === 'text') {
    const text = truncateUtf8(String(value ?? '').trim(), MAX_ALERT_TEXT);
    if (text) a.text = text;
    else delete a.text;
  } else if (field === 'style') {
    if (!ALERT_STYLES.some((s) => s.value === value)) return false;
    a.style = value;
  } else if (field === 'color') {
    if (!/^#[0-9a-fA-F]{6}$/.test(value)) return false;
    a.color = value.toUpperCase();
  } else {
    return false;
  }
  return true;
}

// The condition of a rule, "if": one other value (`key`; '' takes the condition away) that
// must be above or below a limit as well.
export function setAlertCondition(cfg, index, rule, field, value) {
  const a = cfg.values[index]?.alerts?.[rule];
  if (!a) return false;
  if (field === 'key') {
    if (value) a.if = { key: value, when: 'above', limit: value === 'rpm' ? ENGINE_RUNS_RPM : 0 };
    else delete a.if;
  } else if (!a.if) {
    return false;
  } else if (field === 'when') {
    a.if.when = value === 'below' ? 'below' : 'above';
  } else if (field === 'limit') {
    const n = typedNumber(value);
    if (!Number.isFinite(n)) return false;
    a.if.limit = ownNumber(shownUnit(a.if.key, cfg), n);
  } else {
    return false;
  }
  return true;
}

// The values a condition can look at: what the profile has and what is in the value list,
// without `own`, the value the alert is of.
export function conditionValues(cfg, catalog, own) {
  const keys = new Set([...(catalog?.values || []), ...cfg.values].map((v) => v.key));
  keys.delete(own);
  return [...keys].map((key) => ({ key, label: valueDisplay(key, cfg, catalog).label }));
}

// One line for the value list, e.g. "above 105, below 100 if RPM above 500 for 2 s".
// `labelOf` names the value of a condition; `shown` gives a limit as a person sees it, of that
// value or (without a key) of the alert's own.
export function alertSummary(alerts, labelOf = (key) => key, shown = (limit) => limit) {
  const limit = (a, key) => `${a.when === 'below' ? 'below' : 'above'} ${shown(a.limit, key)}`;
  return (alerts || []).map((a) => {
    let text = limit(a);
    if (a.when === 'bit') text = a.text ? `${a.text} (bit ${a.bit})` : `bit ${a.bit}`;
    if (a.if) text += ` if ${labelOf(a.if.key)} ${limit(a.if, a.if.key)}`;
    if (a.forMs) text += ` for ${a.forMs / 1000} s`;
    const shows = [];
    if (a.keepMs) shows.push(`at least ${a.keepMs / 1000} s`);
    if (a.showMs) shows.push(`at most ${a.showMs / 1000} s`);
    if (a.otherPages === false) shows.push('only on its own page');
    return shows.length ? `${text} (${shows.join(', ')})` : text;
  }).join(', ');
}

// At most `max` bytes of UTF-8, never half a character.
export function truncateUtf8(text, max) {
  let out = '';
  let bytes = 0;
  for (const ch of text) {
    const n = new TextEncoder().encode(ch).length;
    if (bytes + n > max) break;
    out += ch;
    bytes += n;
  }
  return out;
}

// Names of the bits of a bit mask signal: the `bits` that the profile took from the DBC
// comment ("0 - Oil Temperature" per line), plus value-table entries that are powers of two.
// Returns { bit: name } for bits 0..31.
export function bitNames(signal) {
  const names = {};
  if (!signal) return names;
  for (const [raw, text] of Object.entries(signal.values || {})) {
    const n = Number(raw);
    if (n > 0 && Number.isInteger(Math.log2(n)) && Math.log2(n) <= 31) names[Math.log2(n)] = String(text).trim();
  }
  for (const [bit, text] of Object.entries(signal.bits || {})) {
    if (Number(bit) <= 31) names[Number(bit)] = String(text).trim();
  }
  return names;
}

// The dashboard keeps a value as a float, which is exact up to 24 bits: in a wider signal it
// cannot tell the bits apart, so a bit alert could look at the wrong one.
export const MAX_ALERT_BITS = 24;
export const tooWideForBits = (signal) => (signal?.len || 0) > MAX_ALERT_BITS;

// The signals.json entry of a catalog value ({ msg, ext, signal }), or null.
export function findSignalDef(signals, ref) {
  if (!signals || !ref || ref.signal === undefined) return null;
  for (const m of signals.messages || []) {
    for (const s of m.signals || []) {
      const r = s.ref || { msg: m.id, ext: !!m.ext, signal: s.name };
      if (r.msg === ref.msg && !!r.ext === !!ref.ext && r.signal === ref.signal) return s;
    }
  }
  return null;
}
