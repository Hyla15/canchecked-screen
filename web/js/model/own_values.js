// Values that do not come from the CAN bus: the G-forces of the dashboard's own sensor, and the
// difference of two values ("A minus B", display.json "differences"). They have a key, a label and a
// unit like any other value. The same rules as lib/dashcore (own_value.h, value_catalog.cpp
// addOwnValues()); test/fixtures/own_values.json has examples for both.

import { channelById } from '../profile/channels.js';
import { GAUGE_DEFAULTS } from './gauge_defaults.js';
import { logOf, removeFromLog } from './log_settings.js';
import { mapNames, mapsIn, renameInMap } from './map_items.js';

// To the right (in a right-hand bend) and forwards (while the car accelerates) are positive.
export const MOTION = [
  { key: 'g_lat', label: 'G lat', about: 'G-force to the sides', twoWays: true },
  { key: 'g_long', label: 'G long', about: 'G-force forwards and back', twoWays: true },
  { key: 'g_total', label: 'G total', about: 'G-force in any direction', twoWays: false },
];
export const MAX_DIFFERENCES = 8;

export const differenceKey = (id) => `diff${id}`;
const motionOf = (key) => MOTION.find((m) => m.key === key);

export const differencesOf = (cfg) => cfg?.differences || [];
// { id, a, b } of a key that is a difference; undefined for any other.
export const differenceOf = (key, cfg) => differencesOf(cfg).find((d) => differenceKey(d.id) === key);
export const isDifference = (key) => typeof key === 'string' && /^diff[1-8]$/.test(key);
export const fromCan = (key) => !motionOf(key) && !isDifference(key);

// Whether the firmware knows `key` as that of a value (ValueSource::fromKey()): a channel, a signal of the
// DBC ("768:RPM", "x419360254:Name"), or one that does not come from the CAN bus.
export function isKey(key) {
  if (channelById(key) || motionOf(key) || isDifference(key)) return true;
  const m = /^(x?)(\d{1,10}):.+$/s.exec(typeof key === 'string' ? key : '');
  return !!m && Number(m[2]) <= (m[1] ? 0x1FFFFFFF : 0x7FF);
}

// The channel whose unit a value has: its own, or that of the A of a difference. Null: none.
export const unitChannel = (key, cfg) => channelById(differenceOf(key, cfg)?.a ?? key);

// A value in the catalog of the active profile. A channel is known without it.
function canEntry(key, catalog) {
  const entry = catalog?.values?.find((v) => v.key === key);
  const channel = channelById(key);
  if (entry || !channel) return entry;
  return { key, label: channel.label, unit: channel.unit, decimals: channel.decimals, available: false, channel: true };
}

// Whether A minus B means something: both the same kind of value, not one that is no number (a bit
// mask), and not the same one. What a signal measures is only known from its unit.
export function sameKind(a, b) {
  if (!a || !b || a.key === b.key) return false;
  const quantity = (e) => channelById(e.key).quantity;
  if (a.channel && b.channel) return quantity(a) === quantity(b) && quantity(a) !== 'bitmask';
  return (a.unit || '') === (b.unit || '') && (!!a.unit || (!a.channel && !b.channel));
}

// What the catalog has for a value that does not come from the CAN bus, also for one that was not
// saved yet; undefined for any other.
export function ownEntry(key, cfg, catalog) {
  const m = motionOf(key);
  if (m) return { key, label: m.label, unit: 'g', decimals: 2, available: true, channel: false, gaugeMin: m.twoWays ? -1 : 0, gaugeMax: 1 };
  const d = differenceOf(key, cfg);
  if (!d) return undefined;
  const a = canEntry(d.a, catalog);
  const b = canEntry(d.b, catalog);
  if (!a || !b) return { key, label: `${d.a} - ${d.b}`, unit: '', decimals: 0, available: false, channel: false, gaugeMin: 0, gaugeMax: 100 };
  const [from, to] = GAUGE_DEFAULTS[d.a] || [a.gaugeMin ?? 0, a.gaugeMax ?? 100];
  return {
    key, label: `${a.label} - ${b.label}`, unit: a.unit || '', decimals: Math.max(a.decimals, b.decimals),
    available: !!(a.available && b.available && sameKind(a, b)), channel: false, gaugeMin: -(to - from) / 2, gaugeMax: (to - from) / 2,
  };
}

// What the catalog says about any value: { label, unit (its own), available, ... }; undefined for one it does not know.
export const catalogEntry = (key, cfg, catalog) => ownEntry(key, cfg, catalog) || catalog?.values?.find((v) => v.key === key);

// Where the arc of "From the middle" starts for one with two directions.
export const ownMiddle = (key) => (isDifference(key) || motionOf(key)?.twoWays ? 0 : undefined);

// The values that A can be (without `a`), or B for that A: those of the profile and of the value list
// that something can be taken from.
export function differenceChoices(cfg, catalog, a) {
  const all = [...new Set([...(catalog?.values || []), ...(cfg.values || [])].map((v) => v.key))].filter(fromCan)
    .map((key) => canEntry(key, catalog)).filter((e) => e && (e.available || e.channel));
  const matches = (e) => all.filter((other) => sameKind(e, other));
  if (a === undefined) return all.filter((e) => matches(e).length > 0);
  const of = canEntry(a, catalog);
  return of ? matches(of) : [];
}

const rulesOf = (cfg) => (Array.isArray(cfg.pageRules) ? cfg.pageRules : []);

// The keys of the value list, of what the cold engine, the page rules, the correction maps and the logs look at, and of what its differences are of.
export const usedKeys = (cfg) => [...new Set([
  ...cfg.values.map((v) => v.key), ...(cfg.coldEngine?.enabled && cfg.coldEngine.key && fromCan(cfg.coldEngine.key) ? [cfg.coldEngine.key] : []),
  ...rulesOf(cfg).map((r) => r.key).filter(fromCan), ...mapsIn(cfg).flatMap(({ it }) => mapNames(it)).filter(fromCan), ...differencesOf(cfg).flatMap((d) => [d.a, d.b]),
  ...logOf(cfg).values.filter(fromCan),
])];

// What a new difference starts with: the mixture against what it should be, or the first that this
// profile has two of. Null when there is nothing, or no place, for one more.
export function firstDifference(cfg, catalog) {
  if (differencesOf(cfg).length >= MAX_DIFFERENCES) return null;
  const can = differenceChoices(cfg, catalog);
  const a = ['afr', 'lambda'].map((key) => can.find((e) => e.key === key && e.available)).find(Boolean)
    || can.find((e) => e.available) || can[0];
  if (!a) return null;
  const others = differenceChoices(cfg, catalog, a.key);
  return { a: a.key, b: (others.find((e) => e.available) || others[0]).key };
}

// Adds A minus B and returns its key; null when there are eight.
export function addDifference(cfg, { a, b }) {
  const taken = new Set(differencesOf(cfg).map((d) => d.id));
  for (let id = 1; id <= MAX_DIFFERENCES; id++) {
    if (taken.has(id)) continue;
    cfg.differences = [...differencesOf(cfg), { id, a, b }];
    return differenceKey(id);
  }
  return null;
}

// Changes A or B. A B that does not go with the new A becomes the first that does.
export function setDifference(cfg, catalog, key, side, value) {
  const d = differenceOf(key, cfg);
  if (!d) return;
  d[side] = value;
  if (side !== 'a') return;
  const others = differenceChoices(cfg, catalog, value);
  if (!others.some((e) => e.key === d.b) && others.length) d.b = others[0].key;
}

// Whether the cold engine looks at the value `key` (model/cold_engine.js).
export const coldLooksAt = (cfg, key) => cfg.coldEngine?.key === key;

// The rules for the pages (model/page_rules.js) that look at the value `key`, by their number (from 1).
export const rulesLookingAt = (cfg, key) => rulesOf(cfg).flatMap((r, i) => (r.key === key ? [i + 1] : []));

// Whether a page or an alert of another value uses `key`.
export function isUsed(cfg, key) {
  return JSON.stringify([cfg.pages || [], cfg.values.map((v) => v.alerts || [])]).includes(JSON.stringify(key));
}

// Takes a difference away, wherever it is used: the next one gets its number, and must not show up
// in its places. The page rules that looked at it go too, and the logs do not have it any more; a correction map has no value there then. A cold engine that looked at it is off, without a value: it does not go on with another
// one that nobody chose.
export function removeDifference(cfg, key) {
  cfg.differences = differencesOf(cfg).filter((d) => differenceKey(d.id) !== key);
  if (!cfg.differences.length) delete cfg.differences;
  cfg.values = cfg.values.filter((v) => v.key !== key);
  for (const v of cfg.values) for (const a of v.alerts || []) if (a.if?.key === key) delete a.if;
  if (rulesLookingAt(cfg, key).length) {
    cfg.pageRules = rulesOf(cfg).filter((r) => r.key !== key);
    if (!cfg.pageRules.length) delete cfg.pageRules;
  }
  removeFromLog(cfg, key);
  if (coldLooksAt(cfg, key)) cfg.coldEngine = { ...cfg.coldEngine, enabled: false, key: '' };
  const clear = (keys) => (Array.isArray(keys) ? keys.map((k) => (k === key ? '' : k)) : keys);
  for (const page of cfg.pages || []) {
    if (page.assign !== undefined) page.assign = clear(page.assign);
    for (const old of Object.values(page.saved || {})) if (old.assign !== undefined) old.assign = clear(old.assign);
    if (!page.custom?.items) continue;
    page.custom.items = page.custom.items.filter((it) => it.key !== key).map((it) => (it.type === 'map' && mapNames(it).includes(key)
      ? renameInMap(it, (k) => (k === key ? '' : k)) : it));
    for (const it of page.custom.items) {
      for (const part of it.parts || []) if (part.key === key) delete part.key;
      if (it.helpKey === key) delete it.helpKey;
    }
  }
}
