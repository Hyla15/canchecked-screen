// Analog gauges in the browser: the same rules as lib/dashcore/src/dashcore/gauge.cpp, so
// the Display tab previews a dial where the screen draws it (test/js/gauge.test.mjs checks
// the same cases as the native tests). Pure functions; pages/gauge_svg.js draws them.
//
// Angles are in degrees: 0 points right and they grow clockwise (the y axis points down).

export const STYLES = [
  { value: 'number', label: 'Number' },
  { value: 'gauge', label: 'Gauge' },
  { value: 'both', label: 'Gauge + number' },
];

export const hasDial = (style) => style === 'gauge' || style === 'both';

export function normalizeStyle(style) {
  return STYLES.some((s) => s.value === style) ? style : 'number';
}

// The scale a channel's gauge starts with (gauge.cpp kDefaultScales).
export const GAUGE_DEFAULTS = {
  rpm: [0, 8000], tps: [0, 100], map: [0, 200], clt: [40, 120], iat: [0, 80], afr: [10, 20],
  lambda: [0.7, 1.3], afr_target: [10, 20], lambda_target: [0.7, 1.3], batt: [10, 16], ign_adv: [-10, 50],
  oil_press: [0, 700], oil_temp: [40, 160], fuel_press: [0, 600], egt1: [0, 1000], gear: [0, 6], speed: [0, 200],
};

// The scale of a value: display.json's "gaugeMin"/"gaugeMax" over the dashboard's default
// (catalog "gaugeMin"/"gaugeMax", else the table above, else 0-100). An override that
// would end the scale at or below its start is ignored.
export function gaugeScale(key, cfg, catalog) {
  const entry = catalog?.values?.find((v) => v.key === key);
  let def = { min: 0, max: 100 };
  if (entry && Number.isFinite(entry.gaugeMin) && Number.isFinite(entry.gaugeMax)) def = { min: entry.gaugeMin, max: entry.gaugeMax };
  else if (GAUGE_DEFAULTS[key]) def = { min: GAUGE_DEFAULTS[key][0], max: GAUGE_DEFAULTS[key][1] };
  const ov = cfg?.values?.find((v) => v.key === key) || {};
  const s = {
    min: Number.isFinite(ov.gaugeMin) ? ov.gaugeMin : def.min,
    max: Number.isFinite(ov.gaugeMax) ? ov.gaugeMax : def.max,
  };
  return s.min < s.max ? s : def;
}

export const MIN_RADIUS = 24;
const PAD = 2;
const OPEN_BELOW = 0.74;
const roomBelow = (style) => (style === 'both' ? 0.66 : 0.36);

function box(cx, y0, y1, halfW) {
  const x = Math.round(cx - halfW);
  const y = Math.round(y0);
  return { x, y, w: Math.round(cx + halfW) - x, h: Math.round(y1) - y };
}

// Where the dial goes in a w x h area: { cx, cy, r, start, sweep, number, label, valid }.
export function gaugeGeometry(w, h, style) {
  const g = { cx: 0, cy: 0, r: 0, start: 0, sweep: 0, number: null, label: null, valid: false };
  const width = w - 2 * PAD;
  const height = h - 2 * PAD;
  if (width <= 0 || height <= 0) return g;
  const below = roomBelow(style);
  const r270 = Math.min(width / 2, height / (1 + OPEN_BELOW));
  const r180 = Math.min(width / 2, height / (1 + below));
  g.cx = w / 2;
  if (r180 <= r270 * 1.08) {
    g.r = Math.floor(r270);
    g.start = 135;
    g.sweep = 270;
    g.cy = height >= 2 * g.r ? h / 2 : PAD + (height - (1 + OPEN_BELOW) * g.r) / 2 + g.r;
    const { r } = g;
    if (style === 'both') {
      g.number = box(g.cx, g.cy + 0.12 * r, g.cy + 0.46 * r, 0.46 * r);
      g.label = box(g.cx, g.cy + 0.50 * r, g.cy + 0.70 * r, 0.40 * r);
    } else {
      g.label = box(g.cx, g.cy + 0.22 * r, g.cy + 0.50 * r, 0.42 * r);
    }
  } else {
    g.r = Math.floor(r180);
    g.start = 180;
    g.sweep = 180;
    g.cy = PAD + (height - (1 + below) * g.r) / 2 + g.r;
    const { r } = g;
    if (style === 'both') {
      g.number = box(g.cx, g.cy + 0.10 * r, g.cy + 0.46 * r, 0.90 * r);
      g.label = box(g.cx, g.cy + 0.46 * r, g.cy + 0.66 * r, 0.80 * r);
    } else {
      g.label = box(g.cx, g.cy + 0.08 * r, g.cy + 0.36 * r, 0.80 * r);
    }
  }
  g.valid = g.r >= MIN_RADIUS;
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
export function gaugeZones(alerts, scale) {
  const zones = [];
  for (const a of alerts || []) {
    if (a.when === 'bit' || !Number.isFinite(Number(a.limit))) continue;
    const f = gaugeFraction(Number(a.limit), scale);
    const z = a.when === 'below' ? { from: 0, to: f } : { from: f, to: 1 };
    if (z.to > z.from) zones.push({ ...z, color: a.color || '#FF0000' });
  }
  return zones;
}

// The page's styles per slot, padded to `slots` with "number".
export function slotStyles(page, slots) {
  const out = [];
  for (let i = 0; i < slots; i++) out.push(normalizeStyle((page.styles || [])[i]));
  return out;
}
