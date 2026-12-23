// The gauge designs on a round plate: their shapes and texts, the same as
// lib/dashcore/src/dashcore/gauge_plate.cpp (test/fixtures/gauge_designs.json has the shapes
// recorded). Their sizes are those of docs/gauge-designs.svg, where a plate has a radius of 78 and
// a rim of 2 around that: every number below is in those units. gauge_design.js calls these for
// the designs they are for, and explains the shapes. What is new in them here:
//   arc:  x, y: its middle; r2: its inner radius at a1 (r1 is the one at a0)
//   disc: cut, y0, y1: only what lies between those heights
//   line: flat: straight ends instead of round ones

import { designValues, gaugeAngle, gaugeTickText, gaugeTicks } from './gauge.js';
import { mixColor } from './color.js';
import { partTexts, partsDial, partsMoving } from './gauge_parts.js';
import { BAND_SCALE, PLATE_EDGE, blockPlace, pen, zoneAt, zonePieces } from './plate_pen.js';

export const ZONE_LOW = 7 / 27;
export const ZONE_HIGH = 20 / 27;

const POINTER_SCALE = { thin: 0.6, normal: 1, thick: 1.6 };

// The band of a design: its outer and inner radius, and whether its thickness can be chosen.
const BANDS = {
  zones: [70.5, 61.5, true], peak: [70.5, 57.5, true], middle: [65.5, 54.5, true], picture: [71, 61, true],
  rays: [71, 57, true], limit: [70.5, 61.5, true], level: [70.5, 67.5, false], rolling: [71, 69, false],
};
function bandOf(look) {
  const [outer, inner, choice] = BANDS[look.design] || BANDS.zones;
  return { outer, inner: choice ? outer - (outer - inner) * BAND_SCALE[look.band] : inner };
}

// The band of Swell: 3 at the start of the scale, 20 at its end.
const SWELL_OUTER = 71;
const swellInner = (look, fraction) => SWELL_OUTER - (3 + 17 * fraction) * BAND_SCALE[look.band];

const RAYS = 51;
const RAY_SHARE = 0.4;
const LEVEL_REACH = 68;     // the glass is filled from this far under the middle to as far above it
const ROLLING_STEP = 42;    // degrees between two numbers
const ROLLING_SIDE = 78;    // how far to the side of the top the scale is seen

// A band between two fractions of the scale, with the pen `p`.
const bandWith = (g, p) => (outer, inner, innerEnd, from, to, color, more) => p.arc(outer, inner, innerEnd, gaugeAngle(g, from), gaugeAngle(g, to), color, more);

function levelAngle(fraction) {
  return (Math.asin(Math.max(-1, Math.min(1, 1 - 2 * fraction))) * 180) / Math.PI;
}

const rollingAngle = (t, value, at) => 270 + ((value - at) / t.step) * ROLLING_STEP;

// A value as a design draws it, with what is not given filled in; all places are fractions of its
// scale. `color`: of its meter instead of its own, an alert's; `peak`: -1 for none; `mark`: of Limit, the
// RPM to stay under while the engine is cold, -1 when it is not.
const valueOf = (v) => ({
  zones: [], low: ZONE_LOW, high: ZONE_HIGH, middle: 0.5, fresh: false, fraction: 0, peak: -1, mark: -1, color: null, ...v,
});

// The static part of a plate. `n`: normalizeLook(); `c`: lookColors(); `values`: what it shows.
export function plateDial(g, n, c, values) {
  if (designValues(n.design) > 1) return partsDial(g, n, c, values);
  const out = [];
  const p = pen(g, out);
  const band = bandWith(g, p);
  const v = valueOf(values[0]);
  const base = c.face || '#000000';
  p.plate(c);
  const b = bandOf(n);
  const plain = (from, to, color, more) => band(b.outer, b.inner, b.inner, from, to, color, more);
  const swell = (from, to, color, more) => band(SWELL_OUTER, swellInner(n, from), swellInner(n, to), from, to, color, more);
  const track = { veil: 'track' };
  // The empty band, and the zones of the alerts in it, dimmed.
  const emptyBand = (draw, dim) => {
    if (c.track) draw(0, 1, c.track, track);
    for (const z of v.zones) draw(z.from, z.to, mixColor(z.color, base, dim));
  };
  if (n.design === 'zones') {
    if (v.low > 0) plain(0, v.low, c.low);
    if (v.high > v.low) plain(v.low, v.high, c.fill);
    if (v.high < 1) plain(v.high, 1, c.high);
  } else if (n.design === 'swell') {
    emptyBand(swell, 0.5);
  } else if (n.design === 'rays') {
    for (let i = 0; i < RAYS; i++) {
      const [from, to] = blockPlace(RAYS, RAY_SHARE, i);
      const z = zoneAt(v.zones, (from + to) / 2);
      const color = z ? mixColor(z.color, base, 0.5) : c.track;
      if (color) band(b.outer, b.inner, b.inner, from, to, color, { block: i, ...(z ? {} : track) });
    }
  } else if (n.design === 'level') {
    if (c.track) p.arc(b.outer, b.inner, b.inner, 0, 360, c.track, track);
    for (const z of v.zones) {  // on both sides of the glass
      const low = levelAngle(z.from);
      const high = levelAngle(z.to);
      p.arc(b.outer, b.inner, b.inner, high, low, z.color);
      p.arc(b.outer, b.inner, b.inner, 180 - low, 180 - high, z.color);
    }
  } else if (n.design === 'rolling') {
    if (c.track) plain(0, 1, c.track, track);
  } else {
    emptyBand(plain, 0.6);
  }
  return out;
}

function rollingShapes(p, n, c, v, stale) {
  const t = gaugeTicks(v.scale, 10);
  const range = v.scale.max - v.scale.min;
  const at = v.scale.min + (v.fresh ? v.fraction : 0) * range;
  const side = (t.step * ROLLING_SIDE) / ROLLING_STEP;
  for (const z of v.zones) {
    const from = Math.max(v.scale.min + z.from * range, at - side);
    const to = Math.min(v.scale.min + z.to * range, at + side);
    if (to > from) p.arc(71, 66, 66, rollingAngle(t, from, at), rollingAngle(t, to, at), z.color);
  }
  const minor = t.step / t.minors;
  const first = Math.ceil((Math.max(v.scale.min, at - side) - t.first) / minor - 1e-4);
  const last = Math.floor((Math.min(v.scale.max, at + side) - t.first) / minor + 1e-4);
  for (let i = first; i <= last; i++) {
    const major = i % t.minors === 0;
    if (!major && !n.minorTicks) continue;
    const value = t.first + i * minor;
    const a = rollingAngle(t, value, at);
    if (!major) {
      p.spoke(a, 62, 70, 0.75, 0.75, c.minor);
      continue;
    }
    p.spoke(a, 56, 70, 1.5, 1.5, c.major);
    if (n.scaleNumbers) p.number(a, 43.5, 14, gaugeTickText(t, value), c.numbers);
  }
  if (v.fresh && v.peak >= 0) {
    const a = rollingAngle(t, v.scale.min + v.peak * range, at);
    if (Math.abs(a - 270) <= ROLLING_SIDE) p.spoke(a, 53, 74, 1.5, 1.5, c.digits);
  }
  p.spoke(270, 77, 60, 7 * POINTER_SCALE[n.needle], 0, !v.fresh ? stale : (v.color || c.needle));
}

// What moves with the values, and the marks of their peaks.
export function plateValue(g, n, c, values, { stale = '#424242', background = '#000000' } = {}) {
  if (designValues(n.design) > 1) return partsMoving(g, n, c, values, { background });
  const out = [];
  const p = pen(g, out);
  const band = bandWith(g, p);
  const v = valueOf(values[0]);
  const b = bandOf(n);
  const f = v.fresh ? Math.max(0, Math.min(1, v.fraction)) : 0;
  const behind = c.face || background;
  // A filled stretch, in a zone's colour where it crosses one.
  const fill = (from, to, draw) => {
    if (!v.fresh || to - from < 0.002) return;
    for (const [f0, f1, z] of zonePieces(v.zones, from, to)) draw(f0, f1, v.color || (z ? z.color : c.fill));
  };
  const plain = (from, to, color) => band(b.outer, b.inner, b.inner, from, to, color);
  const pointer = (a, from, to, halfWidth) => p.spoke(a, from, to, halfWidth, halfWidth, !v.fresh ? stale : (v.color || c.needle));
  const k = POINTER_SCALE[n.needle];
  if (n.design === 'zones') {
    const a = gaugeAngle(g, f);
    p.spoke(a, 55, 77, 2.5 * k + 2.5, 2.5 * k + 2.5, behind, { veil: 'face' });
    pointer(a, 56, 76, 2.5 * k);
  } else if (n.design === 'middle') {
    fill(Math.min(v.middle, f), Math.max(v.middle, f), plain);
    p.spoke(gaugeAngle(g, v.middle), 50, 69, 1.5, 1.5, c.needle);
  } else if (n.design === 'swell') {
    fill(0, f, (from, to, color) => band(SWELL_OUTER, swellInner(n, from), swellInner(n, to), from, to, color));
  } else if (n.design === 'rays') {
    const lit = v.fresh ? Math.max(0, Math.min(RAYS, Math.round(f * RAYS))) : 0;
    for (let i = 0; i < lit; i++) {
      const [from, to] = blockPlace(RAYS, RAY_SHARE, i);
      const z = zoneAt(v.zones, (from + to) / 2);
      band(b.outer, b.inner, b.inner, from, to, v.color || (z ? z.color : c.fill), { block: i });
    }
    pointer(gaugeAngle(g, f), 52, 74, 1.5 * k);
  } else if (n.design === 'level') {
    if (v.fresh) {
      const z = zoneAt(v.zones, f);
      const color = v.color || (z && z.color);
      const top = LEVEL_REACH * (1 - 2 * f);
      p.slice(LEVEL_REACH, top, LEVEL_REACH, color ? mixColor(color, '#000000', 0.68) : c.fill);
      p.slice(LEVEL_REACH, top - 1.5, top + 1.5, color || c.tip);
    }
  } else if (n.design === 'rolling') {
    rollingShapes(p, n, c, v, stale);
    return out;
  } else {
    fill(0, f, plain);
  }
  if (n.design === 'limit' && v.mark >= 0) p.spoke(gaugeAngle(g, Math.min(1, v.mark)), 58, 74, 2, 2, c.tip);
  if (v.peak < 0) return out;
  const a = gaugeAngle(g, Math.min(1, v.peak));
  if (n.design === 'peak') {
    p.spoke(a, 55, 74, 2.5, 2.5, c.tip);
  } else if (n.design === 'level') {
    const y = LEVEL_REACH * (1 - 2 * Math.min(1, v.peak));
    p.slice(LEVEL_REACH, y - 0.75, y + 0.75, c.digits);
  } else {
    p.spoke(a, b.inner - 3, b.outer + 2, 2.25, 2.25, behind, { veil: 'face' });
    p.spoke(a, b.inner - 3, b.outer + 2, 1.25, 1.25, c.digits);
  }
  return out;
}

// Where the zones of a value and the middle of its arc are, as fractions of its scale: as chosen
// (`low`, `high`, `middle`; undefined: not), otherwise the zones begin and end at the limits of its
// alerts (plate_gauge.cpp placeOnScale).
export function placesOnScale(zones, { low, high, middle } = {}) {
  let from = 0;
  let to = 1;
  for (const z of zones) {
    if (z.from <= 0 && z.to < 1) from = Math.max(from, z.to);
    if (z.to >= 1 && z.from > 0) to = Math.min(to, z.from);
  }
  const out = { low: low ?? (from > 0 ? from : ZONE_LOW), high: high ?? (to < 1 ? to : ZONE_HIGH), middle: middle ?? 0.5 };
  if (out.high < out.low) {
    if (low !== undefined && high === undefined) out.high = out.low;
    else out.low = out.high;
  }
  return out;
}

// Whether a unit goes behind the number ("92 °C"); a longer one goes behind the label.
export const unitBesideNumber = (unit) => [...unit].length <= 2;
export function labelWithUnit(label, unit) {
  if (!unit || label.toLowerCase() === unit.toLowerCase()) return label;
  return label ? `${label} ${unit}` : unit;
}

// The number and the label under it (Level: above it): their baselines, and the room they have.
const TEXTS = {
  zones: { number: 8, label: 28 }, picture: { number: 8, label: 28 }, peak: { number: 5, label: 43, labelRoom: 72 },
  middle: { number: -2, label: 20, numberRoom: 90, labelRoom: 110 }, swell: { numberRoom: 92 }, rays: { numberRoom: 92 },
  level: { number: 24, label: -18, size: 26, numberRoom: 120, labelRoom: 110 },
  rolling: { number: 26, label: 46, size: 26, numberRoom: 124, labelRoom: 96 },
  limit: { number: 0, label: 20, labelRoom: 106 },
};

// The texts of a plate: [{ what, value, x, baseline, size, room, color, own, onPatch }]. `what`:
// 'number' (the value with its unit), 'label', 'labelUnit' (a gauge without digits), 'peak' ("max
// 8120"), of Limit 'coldMax' ("Cold, max 4000" while the engine is cold, otherwise the label) and
// 'coldValue' ("Oil T 48 °C", only then), and those of gauge_parts.js; `value`: which of the values; `color`: the role it has the
// colour of, or `own`: that of its value; `onPatch` false: an alert's colour behind its value is not
// behind this text. In the middle at x, `size` pixels to the em, or smaller to stay within `room`.
export function plateTexts(g, n, digits) {
  if (designValues(n.design) > 1) return partTexts(g, n);
  const unit = g.r / PLATE_EDGE;
  const out = [];
  const add = (what, baseline, size, room, color) => out.push({
    what, value: 0, x: g.cx, baseline: g.cy + baseline * unit, size: size * unit, room: room * unit, color, own: false, onPatch: true,
  });
  const limit = n.design === 'limit';
  const t = { number: 6, label: 26, numberRoom: 104, labelRoom: 88, size: 24, ...TEXTS[n.design] };
  if (digits) {
    add('number', t.number, t.size, t.numberRoom, 'digits');
    add(limit ? 'coldMax' : 'label', t.label, 12, t.labelRoom, 'label');
  } else {
    add(limit ? 'coldMax' : 'labelUnit', n.design === 'rolling' ? 30 : 5, 14, t.numberRoom, 'label');
  }
  if (limit) add('coldValue', digits ? 38 : 25, 12, digits ? 90 : 104, 'label');
  if (n.design === 'peak') add('peak', 26, 12, 96, 'tip');
  return out;
}
