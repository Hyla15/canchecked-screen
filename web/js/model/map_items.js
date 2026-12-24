// The correction maps on the pages: which there are, what a change does to what they collected, and what
// keeps one from working. The rules themselves are in correction_map.js.

import { MAX_MAPS, NEW_MAP, mapKey, mapKeys, mixtureUnit } from './correction_map.js';
import { differenceOf } from './own_values.js';

/** Every map on the pages of `cfg`: { page, it, key }, `page` from 0. Two with the same key are one map. */
export const mapsIn = (cfg) => (cfg?.pages || []).flatMap((page, i) => (page.layout === 'custom' && Array.isArray(page.custom?.items)
  ? page.custom.items.filter((it) => it.type === 'map').map((it) => ({ page: i, it, key: mapKey(it) })) : []));

/** The maps that are different: { key, it, pages }, with the settings of the first one, as the dashboard takes them. */
export function differentMaps(cfg) {
  const out = [];
  for (const { page, it, key } of mapsIn(cfg)) {
    const known = out.find((m) => m.key === key);
    if (!known) out.push({ key, it, pages: [page] });
    else if (!known.pages.includes(page)) known.pages.push(page);
  }
  return out;
}

/** The keys of the maps that start again when `next` is saved in the place of `now`: the ones that measure something else then. */
export function restartedMaps(now, next) {
  const [before, after] = [differentMaps(now), differentMaps(next)].map((maps) => maps.map((m) => m.key));
  // The same names, but one of them is a difference of two other values now.
  const ofOthers = (it) => mapKeys({ ...it, warm: false }).some((key) => {
    const [a, b] = [differenceOf(key, now), differenceOf(key, next)];
    return !!a && !!b && (a.a !== b.a || a.b !== b.b);
  });
  const changed = differentMaps(next).filter((m) => before.includes(m.key) && ofOthers(m.it)).map((m) => m.key);
  // One that only went away keeps what it collected, for when it comes back.
  return [...changed, ...(after.some((key) => !before.includes(key)) ? before.filter((key) => !after.includes(key)) : [])];
}

export const tooManyMaps = (cfg) => differentMaps(cfg).length > MAX_MAPS;

const RULES = ['stayMs', 'low', 'high', 'warm', 'warmKey', 'warmFrom'];

/** When a reading counts is the same for every item with the map of `it`: they show one map. */
export function shareRules(cfg, it) {
  const key = mapKey(it);
  for (const other of mapsIn(cfg)) {
    if (other.it === it || other.key !== key) continue;
    for (const k of RULES) {
      if (it[k] === undefined) delete other.it[k];
      else other.it[k] = it[k];
    }
  }
}

/** What a new map starts with: the one that is there already, or the usual one; `has(key)`: the CAN data has it. */
export function firstMap(cfg, has) {
  const [there] = mapsIn(cfg);
  if (there) return structuredClone(there.it);
  const out = { type: 'map', ...structuredClone(NEW_MAP) };
  if (!has('afr') && has('lambda')) out.measured = 'lambda';
  if (!has('afr_target') && has('lambda_target')) out.target = 'lambda_target';
  return out;
}

/** Every value that a map names, also one that it does not look at now. */
export const mapNames = (o) => [o.across?.key, o.up?.key, o.measured, o.target, o.trim, o.warmKey].filter(Boolean);

/** Gives every value that a map names another name; '' for one that is not there any more. */
export function renameInMap(o, nameOf) {
  const now = (key) => (key ? nameOf(key) || '' : '');
  const out = { ...o, across: { ...o.across, key: now(o.across.key) }, up: { ...o.up, key: now(o.up.key) } };
  for (const k of ['measured', 'target', 'warmKey']) out[k] = now(o[k]);
  if (o.trim) out.trim = now(o.trim);
  if (!out.trim) delete out.trim;
  return out;
}

/**
 * What a person has to know about map `o`: { text, bad }, `bad` when nothing is collected. `entryOf(key)`: { label,
 * unit, available } of a value, its own unit. `odd`: the dashboard says that the last correction could not be one.
 */
export function mapNotes(o, entryOf, { odd = false } = {}) {
  const out = [];
  const gone = (key) => (key ? (entryOf(key).available ? '' : `"${entryOf(key).label}" is not in the CAN data of this profile`) : 'no value is chosen');
  for (const [key, what] of [[o.across.key, 'from left to right'], [o.up.key, 'from the bottom to the top'], [o.measured, 'for the measured mixture']]) {
    if (gone(key)) out.push({ text: `Nothing is collected: ${what} ${gone(key)}.`, bad: true });
  }
  const fixed = Number.isFinite(o.targetAt);
  const noTarget = fixed ? '' : gone(o.target);
  if (noTarget) out.push({ text: `The correction shows "--": for the wanted mixture ${noTarget}. The measured mixture works without it.` });
  const measured = o.measured ? mixtureUnit(entryOf(o.measured).unit, o.measured) : '';
  const target = !fixed && o.target ? mixtureUnit(entryOf(o.target).unit, o.target) : '';
  if (!gone(o.measured) && !noTarget && !fixed) {
    if (measured && target && measured !== target) {
      out.push({ text: `One of the two is in AFR and the other in lambda. That is converted: lambda 1 is AFR 14.7.` });
    } else if (!measured || !target) {
      const names = [[o.measured, measured], [o.target, target]].filter(([, unit]) => !unit).map(([key]) => `"${entryOf(key).label}"`);
      out.push({ text: `The profile does not say whether ${names.join(' and ')} ${names.length > 1 ? 'are' : 'is'} AFR or lambda. They have to be the same kind: nothing is converted.` });
    }
  }
  if (!gone(o.measured) && !measured && o.low === undefined && o.high === undefined) {
    out.push({ text: 'Only readings between 10 and 18 count, as if it is AFR. For lambda, fill in the range yourself.' });
  }
  if (o.trimForm === 'off') out.push({ text: o.trim ? `The lambda correction "${entryOf(o.trim).label}" does not count while it is off.` : '' });
  else if (!o.trim) out.push({ text: 'The lambda correction does not count: no value is chosen for it.' });
  else if (gone(o.trim)) out.push({ text: `The correction shows "--": for the lambda correction ${gone(o.trim)}.` });
  if (o.warm && gone(o.warmKey)) out.push({ text: `Readings of a cold engine count too: for its temperature ${gone(o.warmKey)}.` });
  if (odd) out.push({ text: 'The last correction could not be right (more than 4 or less than 0.25) and does not count. Check whether both are AFR or both lambda, and the form of the lambda correction.' });
  return out.filter((n) => n.text);
}
