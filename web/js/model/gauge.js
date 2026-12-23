// Analog gauges in the browser: the same rules as lib/dashcore/src/dashcore/gauge.cpp, so
// the Display tab previews a dial where the screen draws it (test/js/gauge.test.mjs checks
// the same cases as the native tests). Pure functions; pages/gauge_svg.js draws them.
//
// Angles are in degrees: 0 points right and they grow clockwise (the y axis points down).

import { shownNumber } from '../profile/units.js';
import { GAUGE_DEFAULTS, GAUGE_MIDDLES } from './gauge_defaults.js';
import { ownEntry, ownMiddle } from './own_values.js';
import { shownUnit } from './shown_unit.js';

export const STYLES = [
  { value: 'number', label: 'Number' },
  { value: 'gauge', label: 'Gauge' },
  { value: 'both', label: 'Gauge + number' },
];

export const hasDial = (style) => style === 'gauge' || style === 'both';

export function normalizeStyle(style) {
  return STYLES.some((s) => s.value === style) ? style : 'number';
}

// The scale of a value: display.json's "gaugeMin"/"gaugeMax" over the dashboard's default
// (catalog "gaugeMin"/"gaugeMax", else the table above, else 0-100). An override that
// would end the scale at or below its start is ignored. In another unit its ends become round
// numbers: 0-1200 kPa is 0-180 psi, not 174. An override that is a short number in that unit
// stays as it is: someone typed it. `own`: the ends that a gauge has of its own, the same way.
export function gaugeScale(key, cfg, catalog, own = {}) {
  const entry = ownEntry(key, cfg, catalog) || catalog?.values?.find((v) => v.key === key);
  let def = { min: 0, max: 100 };
  if (entry && Number.isFinite(entry.gaugeMin) && Number.isFinite(entry.gaugeMax)) def = { min: entry.gaugeMin, max: entry.gaugeMax };
  else if (GAUGE_DEFAULTS[key]) def = { min: GAUGE_DEFAULTS[key][0], max: GAUGE_DEFAULTS[key][1] };
  const listed = cfg?.values?.find((v) => v.key === key) || {};
  const ov = { gaugeMin: own.gaugeMin ?? listed.gaugeMin, gaugeMax: own.gaugeMax ?? listed.gaugeMax };
  let s = {
    min: Number.isFinite(ov.gaugeMin) ? ov.gaugeMin : def.min,
    max: Number.isFinite(ov.gaugeMax) ? ov.gaugeMax : def.max,
  };
  const valid = s.min < s.max;
  if (!valid) s = def;
  const unit = shownUnit(key, cfg);
  if (!unit) return s;
  const min = shownNumber(unit, s.min);
  const max = shownNumber(unit, s.max);
  const typed = (end, v) => valid && Number.isFinite(end) && decimalsOf(v) <= unit.decimals + 1;
  const round = roundEnds(min, max);
  return { min: typed(ov.gaugeMin, min) ? min : round.min, max: typed(ov.gaugeMax, max) ? max : round.max };
}

// Round ends around min..max (gauge.cpp roundEnds): whole steps of 1, 2 or 5 x 10^n, at most ten
// of them. What lies outside the last whole step may be lost when it is at most a twentieth.
function roundEnds(min, max) {
  const range = max - min;
  const least = range / 10;
  const base = 10 ** Math.floor(Math.log10(least));
  const step = [1, 2, 5, 10].map((m) => m * base).find((x) => x >= least * (1 - 1e-4));
  const at = (n) => Number((n * step).toPrecision(9)) + 0;  // + 0: never -0
  return { min: at(Math.floor((min + range / 20) / step)), max: at(Math.ceil((max - range / 20) / step)) };
}

const PAD = 2;

// The designs (model/gauge_design.js has their colours and shapes). The geometry only needs
// their family: Classic as before; Sport and Vintage have a whole round dial with a rim, so they
// need the room below the centre; Ring and Segments are a thick band with the digits in the
// middle; the others lie on a round plate (model/gauge_plate.js), the last six with more than one
// value (model/gauge_parts.js).
export const DESIGN_IDS = [
  'classic', 'sport', 'ring', 'segments', 'vintage',
  'zones', 'peak', 'middle', 'picture', 'swell', 'rays', 'level', 'rolling', 'limit',
  'rings', 'halves', 'gear', 'trio', 'bars', 'quarters',
];
// How many values a design shows; the ones with more than one are only for an item of "Your own".
const DESIGN_VALUES = { rings: 2, gear: 2, halves: 3, trio: 3, bars: 3, quarters: 5 };
export const designValues = (design) => DESIGN_VALUES[design] || 1;
export const ARC_IDS = ['auto', '270', '240', '180'];
// The looks of items that are no gauge of a value (g_meter.js, graph.js, map_panel.js): only their colours. No gauge
// can have them.
export const PANEL_IDS = ['gmeter', 'graph', 'map'];
const FAMILY = { classic: 'classic', sport: 'face', vintage: 'face', ring: 'band', segments: 'band' };
export const hasPlate = (design) => !(design in FAMILY);
// Smallest outer radius per design; a smaller place shows the number.
export const DESIGN_MIN_RADIUS = {
  classic: 24, sport: 32, ring: 24, segments: 32, vintage: 32,
  ...Object.fromEntries([...DESIGN_IDS, ...PANEL_IDS].filter(hasPlate).map((id) => [id, 36])),
};

// Where the arc of "From the middle" starts for a value without a choice, in its own unit: what the
// mixture should be, 0 for a difference or a G-force with two directions; undefined for another value:
// the middle of its scale.
export const gaugeMiddle = (key) => GAUGE_MIDDLES[key] ?? ownMiddle(key);

export const designOf = (look) => (DESIGN_IDS.includes(look?.design) || PANEL_IDS.includes(look?.design) ? look.design : 'classic');
export const arcOf = (look) => (ARC_IDS.includes(String(look && look.arc)) ? String(look.arc) : 'auto');

// Round dial: how far its drawing reaches below the centre (x r). Half dial (180°): room
// under the centre line for the text (x r).
const OPEN_BELOW = { classic: 0.74, face: 1.0, band: 0.80 };
function roomBelow(family, digits) {
  if (family === 'band') return 0.36;
  if (family === 'face') return digits ? 0.70 : 0.40;
  return digits ? 0.66 : 0.36;
}

// Text boxes: [top, bottom, half width] in x r from the centre, for the digits and the label.
const TEXT = {
  classic: {
    round: { number: [0.12, 0.46, 0.46], label: [0.50, 0.70, 0.40], only: [0.22, 0.50, 0.42] },
    half: { number: [0.10, 0.46, 0.90], label: [0.46, 0.66, 0.80], only: [0.08, 0.36, 0.80] },
  },
  face: {
    round: { number: [0.24, 0.52, 0.40], label: [0.55, 0.73, 0.34], only: [0.30, 0.58, 0.40] },
    half: { number: [0.10, 0.46, 0.80], label: [0.46, 0.62, 0.72], only: [0.08, 0.32, 0.72] },
  },
  band: {
    round: { number: [-0.30, 0.24, 0.58], label: [0.30, 0.52, 0.40], only: [-0.16, 0.16, 0.50] },
    half: { number: [-0.56, -0.04, 0.58], label: [0.06, 0.32, 0.80], only: [-0.40, -0.08, 0.55] },
  },
};

// The scale on a plate: 270°, unless the look or the design says otherwise.
function plateScale(design, arc) {
  if (design === 'rolling') return { start: 192, sweep: 156 };
  if (arc === '180' || (arc === 'auto' && design === 'middle')) return { start: 180, sweep: 180 };
  return arc === '240' ? { start: 150, sweep: 240 } : { start: 135, sweep: 270 };
}

function box(cx, y0, y1, halfW) {
  const x = Math.round(cx - halfW);
  const y = Math.round(y0);
  return { x, y, w: Math.round(cx + halfW) - x, h: Math.round(y1) - y };
}

// Where the dial goes in a w x h area, for `style` ("gauge", or "both" with the digits in the
// dial) and a look ({ design, arc }; none: Classic). Returns { cx, cy, r, start, sweep, half,
// bottom, number, label, design, valid }: a 270° dial open at the bottom (the text goes in the
// opening; 240° ends higher), or in a wide area a 180° dial with the text under it, whichever
// is larger ("auto"), or the arc the look asks for. A dial whose whole circle fits sits in the
// middle, so a square area on a round screen gets a dial that follows the screen's edge.
// `bottom` is how far below the centre the dial's own drawing may reach (x r). A design on a plate
// is always round, and as large as the area allows; its arc is only how much of that the scale
// takes, and its texts are those of plateTexts().
export function gaugeGeometry(w, h, style, look) {
  const design = designOf(look);
  const arc = arcOf(look);
  const family = FAMILY[design];
  const digits = style === 'both';
  const g = {
    cx: 0, cy: 0, r: 0, start: 0, sweep: 0, half: false, bottom: 0, number: null, label: null, design, valid: false,
  };
  const width = w - 2 * PAD;
  const height = h - 2 * PAD;
  if (width <= 0 || height <= 0) return g;
  if (hasPlate(design)) {
    Object.assign(g, { cx: w / 2, cy: h / 2, r: Math.floor(Math.min(width, height) / 2), bottom: 1, ...plateScale(design, arc) });
    g.valid = g.r >= DESIGN_MIN_RADIUS[design];
    return g;
  }
  const openBelow = OPEN_BELOW[family];
  const below = roomBelow(family, digits);
  const r270 = Math.min(width / 2, height / (1 + openBelow));
  const r180 = Math.min(width / 2, height / (1 + below));
  const half = arc === '180' || (arc === 'auto' && r180 > r270 * 1.08);
  g.cx = w / 2;
  if (!half) {
    g.r = Math.floor(r270);
    g.start = arc === '240' ? 150 : 135;
    g.sweep = arc === '240' ? 240 : 270;
    g.cy = height >= 2 * g.r ? h / 2 : PAD + (height - (1 + openBelow) * g.r) / 2 + g.r;
    g.bottom = openBelow;
  } else {
    g.r = Math.floor(r180);
    g.start = 180;
    g.sweep = 180;
    g.half = true;
    g.cy = PAD + (height - (1 + below) * g.r) / 2 + g.r;
    g.bottom = below;
  }
  const t = TEXT[family][half ? 'half' : 'round'];
  const at = (k) => box(g.cx, g.cy + t[k][0] * g.r, g.cy + t[k][1] * g.r, t[k][2] * g.r);
  if (digits) {
    g.number = at('number');
    g.label = at('label');
  } else {
    g.label = at('only');
  }
  g.valid = g.r >= DESIGN_MIN_RADIUS[design];
  return g;
}

export function gaugeFraction(value, scale) {
  if (!(scale.max > scale.min) || !Number.isFinite(value)) return 0;
  return Math.max(0, Math.min(1, (value - scale.min) / (scale.max - scale.min)));
}

export const gaugeAngle = (g, fraction) => g.start + g.sweep * fraction;

export function gaugePoint(g, angle, radius) {
  const a = (angle * Math.PI) / 180;
  return { x: g.cx + radius * Math.cos(a), y: g.cy + radius * Math.sin(a) };
}

export const gaugeMaxIntervals = (r) => (r >= 150 ? 10 : r >= 80 ? 8 : r >= 45 ? 6 : 4);
export const gaugeTickLabels = (r) => r >= 50;

const TOL = 1e-4;
const divides = (range, step) => Math.abs(range / step - Math.round(range / step)) < TOL;

function decimalsOf(x) {
  for (let d = 0; d <= 3; d++) {
    const y = x * 10 ** d;
    if (Math.abs(y - Math.round(y)) < 1e-6 * Math.max(1, Math.abs(y))) return d;
  }
  return 3;
}

// Round tick values (gauge.cpp gaugeTicks): { first, step, majors, minors, divisor, decimals }.
export function gaugeTicks(scale, maxIntervals) {
  const t = { first: 0, step: 0, majors: 0, minors: 1, divisor: 1, decimals: 0 };
  const lo = scale.min;
  const hi = scale.max;
  const range = hi - lo;
  if (!(range > 0) || maxIntervals < 1) return t;
  const mantissas = [1, 2, 2.5, 5];
  const base = 10 ** Math.floor(Math.log10(range / maxIntervals));
  let first = 0;
  let even = 0;
  let firstMant = 0;
  let evenMant = 0;
  let fitting = 0;
  for (let i = 0; i < 12 && fitting < 4; i++) {
    const m = i % 4;
    const step = mantissas[m] * base * 10 ** Math.floor(i / 4);
    const n = range / step;
    if (n > maxIntervals + TOL) continue;
    if (n < 2 - TOL) break;
    fitting++;
    if (first === 0) {
      first = step;
      firstMant = m;
    }
    if (divides(range, step) && divides(lo, step)) {
      even = step;
      evenMant = m;
      break;
    }
  }
  if (first === 0) {
    return { ...t, first: lo, step: range, majors: 2, decimals: Math.max(decimalsOf(lo), decimalsOf(hi)) };
  }
  t.step = even || first;
  const mant = even ? evenMant : firstMant;
  t.first = Math.ceil(lo / t.step - TOL) * t.step;
  t.majors = Math.floor((hi - t.first) / t.step + TOL) + 1;
  t.minors = mant === 1 ? 4 : 5;
  if (Math.max(Math.abs(lo), Math.abs(hi)) >= 2000 && divides(t.step, 100)) t.divisor = 1000;
  t.decimals = Math.max(decimalsOf(t.step / t.divisor), decimalsOf(t.first / t.divisor));
  return t;
}

export function gaugeTickText(t, value) {
  let v = value / t.divisor;
  if (Math.abs(v) < 0.5 * 10 ** -t.decimals) v = 0;
  return v.toFixed(t.decimals);
}

// Coloured stretches of the scale from a value's alert rules (fractions 0..1).
export function gaugeZones(alerts, scale, unit = null) {
  const zones = [];
  for (const a of alerts || []) {
    if (a.when === 'bit' || !Number.isFinite(Number(a.limit))) continue;
    const f = gaugeFraction(shownNumber(unit, Number(a.limit)), scale);
    const z = a.when === 'below' ? { from: 0, to: f } : { from: f, to: 1 };
    if (z.to > z.from) zones.push({ ...z, color: a.color || '#FF0000' });
  }
  return zones;
}
