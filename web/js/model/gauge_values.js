// The values of a gauge with more than one (designValues() in gauge.js), as display.json has them
// (an item's "parts"), and which values suit a design. Pure functions; the editor is
// pages/layout_editor.js.
//
// parts: one per place of the design (DESIGN_PARTS): { key, label, color, gaugeMin, gaugeMax }, each
// optional. The first is the item's own value, so it has no key here. A place without a key is empty.

import { HEX } from './color.js';
import { designOf, designValues } from './gauge.js';
import { partColor } from './gauge_design.js';
import { mapNames } from './map_items.js';

// The values that suit each place of a design, the best first.
const FITS = {
  classic: [['rpm']], sport: [['rpm']], ring: [['tps', 'map']], segments: [['rpm']], vintage: [['oil_press', 'oil_temp', 'clt']],
  zones: [['clt', 'oil_temp']], peak: [['rpm', 'speed']], middle: [['afr', 'lambda', 'ign_adv']], picture: [['rpm', 'speed']],
  swell: [['rpm', 'speed']], rays: [['clt', 'oil_temp']], level: [['tps', 'batt']], rolling: [['rpm', 'speed']],
  limit: [['rpm']],
  rings: [['rpm'], ['oil_temp', 'clt']],
  halves: [['rpm', 'speed'], ['clt'], ['oil_temp', 'iat']],
  gear: [['rpm'], ['gear', 'speed']],
  trio: [['clt'], ['oil_temp', 'batt'], ['iat', 'afr']],
  bars: [['oil_press', 'map'], ['fuel_press', 'tps'], ['batt']],
  quarters: [['rpm', 'speed'], ['clt'], ['oil_temp', 'tps'], ['iat', 'afr'], ['oil_press', 'batt', 'map']],
};

// The parts of an item with the design of `look`, as the firmware writes them; [] for a design with
// one value.
export function normalizeParts(parts, look) {
  const design = designOf(look);
  const count = designValues(design);
  if (count < 2 || !Array.isArray(parts)) return [];
  const out = parts.slice(0, count).map((p, i) => {
    const o = {};
    if (i > 0 && p?.key) o.key = String(p.key);
    if (p?.label) o.label = String(p.label);
    if (HEX.test(p?.color || '') && p.color.toUpperCase() !== partColor(design, i)) o.color = p.color.toUpperCase();
    for (const k of ['gaugeMin', 'gaugeMax']) if (Number.isFinite(p?.[k])) o[k] = p[k];
    return o;
  });
  while (out.length && !Object.keys(out[out.length - 1]).length) out.pop();
  return out;
}

// One part per place, also the empty ones: with the key and the colour each has.
export function filledParts(item) {
  const design = designOf(item.look);
  const parts = normalizeParts(item.parts, item.look);
  return Array.from({ length: designValues(design) }, (_, i) => ({
    ...parts[i], key: i === 0 ? item.key : parts[i]?.key || '', color: parts[i]?.color || partColor(design, i),
  }));
}

// The same for the picture of a design to choose from, where no place may be empty: one that has no value gets one that
// suits it, whether the dashboard has it or not.
export function sampleParts(item) {
  const design = designOf(item.look);
  const every = [...new Set(Object.values(FITS).flat(2))];
  const parts = filledParts(item);
  const taken = parts.map((p) => p.key).filter(Boolean);
  return parts.map((part, i) => {
    if (part.key) return part;
    const key = pick(FITS[design][i], every, taken);
    taken.push(key);
    return { ...part, key };
  });
}

// The keys of the values an item shows, or looks at.
export function keysOf(item) {
  if (item.type === 'graph') return [item.key, item.helpKey].filter(Boolean);
  if (item.type === 'map') return mapNames(item);
  return item.type === 'value' ? [item.key, ...normalizeParts(item.parts, item.look).slice(1).map((p) => p.key).filter(Boolean)] : [];
}

// The first of `wanted` that is offered and not taken, else any that is not; '' without one.
function pick(wanted, offered, taken) {
  return wanted.find((k) => offered.includes(k) && !taken.includes(k)) || offered.find((k) => !taken.includes(k)) || '';
}

// The value that suits a design; `offered`: the keys there are to choose from.
export const fitKey = (design, offered) => pick(FITS[design]?.[0] || [], offered, []);

// The parts for an item that gets the design `design`: the values it had in the places they were in
// (`parts`), and in the others what suits the design.
export function fitParts(design, key, parts, offered) {
  const count = designValues(design);
  if (count < 2) return [];
  const out = [{ ...parts?.[0] }];
  const taken = [key, ...(parts || []).slice(1, count).map((p) => p?.key)].filter(Boolean);
  for (let i = 1; i < count; i++) {
    const had = parts?.[i];
    if (had?.key) {
      out.push({ ...had });
      continue;
    }
    const k = pick(FITS[design][i] || [], offered, taken);
    if (k) taken.push(k);
    out.push(k ? { key: k } : {});
  }
  return out;
}
