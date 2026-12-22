// The gauge designs with more than one value, the same as lib/dashcore/src/dashcore/gauge_parts.cpp:
// every value has a part of the plate, with its meter, its texts, and the patch that an alert colours
// behind those. gauge_plate.js calls these for the designs they are for.

import { mixColor, readableOn } from './color.js';
import { BAND_SCALE, PLATE_EDGE, blockPlace, pen, zoneAt, zonePieces } from './plate_pen.js';

const TRIO = [[0, -40], [-34, 20], [34, 20]];  // the middles of its rings
const BLOCKS = 24;           // of Gear
const BLOCK_SHARE = 9 / 13;  // what part of the room of one it takes

const barAt = (i) => 36 * (i - 1);

// The meter of value `i`, or null: an arc or blocks from angle a0 to a1 (which may be the other way
// round) with its middle at (x, y), or an upright bar at x, from y0 up to y1.
function meterOf(g, n, i) {
  const k = BAND_SCALE[n.band];
  const arc = (middle, width, a0, a1, x = 0, y = 0, kind = 'arc') => ({
    kind, x, y, outer: middle + width / 2, inner: middle + width / 2 - width * k, a0, a1,
  });
  const end = g.start + g.sweep;
  switch (n.design) {
    case 'rings': return i === 0 ? arc(66, 9, g.start, end) : arc(54, 6, g.start, end);
    case 'halves': return [null, arc(66, 9, 120, 240), arc(66, 9, 60, -60)][i];
    case 'gear': return i === 0 ? arc(66, 11, g.start, end, 0, 0, 'blocks') : null;
    case 'trio': return arc(22, 5, 135, 405, ...TRIO[i]);
    case 'bars': return { kind: 'bar', x: barAt(i), y0: 30, y1: -42, half: 7 * k };
    case 'quarters': return i > 0 ? arc(66, 9, 95 + 90 * i, 175 + 90 * i) : null;
    default: return null;
  }
}

// The stretch of a meter between two fractions of its scale.
function stretch(p, m, from, to, color, more) {
  if (m.kind === 'bar') {
    p.bar(m.x, m.y0 + (m.y1 - m.y0) * to, m.y0 + (m.y1 - m.y0) * from, m.half, color, more);
    return;
  }
  const a = m.a0 + (m.a1 - m.a0) * from;
  const b = m.a0 + (m.a1 - m.a0) * to;
  p.moveTo(m.x, m.y);
  p.arc(m.outer, m.inner, m.inner, Math.min(a, b), Math.max(a, b), color, more);
  p.moveTo(0, 0);
}

// Whether the patch of a value lies behind its meter, and not only behind its texts.
const patchUnderMeter = (design) => design === 'trio' || design === 'bars';

// The part of the plate behind value `i`.
function patch(p, design, i, color) {
  if (design === 'rings') p.slice(50, i === 0 ? -50 : 11, i === 0 ? 11 : 50, color);
  if (design === 'halves') p.arc(60, 0, 0, [180, 90, 0][i], [360, 180, 90][i], color);
  if (design === 'gear') p.slice(59, i === 1 ? -59 : 26, i === 1 ? 26 : 59, color);
  if (design === 'trio') p.arc(77, 0, 0, [210, 90, -30][i], [330, 210, 90][i], color);
  if (design === 'bars') p.bar(barAt(i), -57, 52, 16, color);
  if (design === 'quarters') {
    const odd = i % 2 === 1;
    if (i === 0) p.line(p.x(-56), p.y(-0.5), p.x(56), p.y(-0.5), 11.5, 11.5, color);
    // Beside the number in the middle, which is as high as 12 degrees at the edge.
    else p.arc(61, 18, 18, 90 + 90 * i + (odd ? 12 : 0), 180 + 90 * i - (odd ? 0 : 12), color);
  }
}

// A value with what is not given filled in; `used` false: nothing is chosen for this place; `fill`:
// its own colour; `color`: of its meter instead, an alert's; `patch`: an alert's colour behind it.
const valueOf = (v) => ({ used: true, zones: [], fresh: false, fraction: 0, peak: -1, color: null, fill: '#FFFFFF', patch: null, ...v });

export function partsDial(g, n, c, values) {
  const out = [];
  const p = pen(g, out);
  const all = values.map(valueOf);
  if (c.face) p.disc(c.rim ? 78 : PLATE_EDGE, c.face, { veil: 'face' });
  all.forEach((v, i) => {
    if (v.used && v.patch) patch(p, n.design, i, v.patch);
  });
  if (c.rim) p.arc(PLATE_EDGE, 77, 77, 0, 360, c.rim);
  const track = { veil: 'track' };
  all.forEach((v, i) => {
    const m = meterOf(g, n, i);
    if (!v.used || !m) return;
    const base = (patchUnderMeter(n.design) && v.patch) || c.face || '#000000';
    if (m.kind === 'blocks') {
      for (let k = 0; k < BLOCKS; k++) {
        const [from, to] = blockPlace(BLOCKS, BLOCK_SHARE, k);
        const z = zoneAt(v.zones, (from + to) / 2);
        const color = z ? mixColor(z.color, base, 0.35) : c.track;
        if (color) stretch(p, m, from, to, color, { block: k, ...(z ? {} : track) });
      }
      return;
    }
    if (c.track) stretch(p, m, 0, 1, c.track, track);
    for (const z of v.zones) stretch(p, m, z.from, z.to, mixColor(z.color, base, 0.6));
  });
  return out;
}

// What moves with the values, and the marks of their peaks.
export function partsMoving(g, n, c, values, { background = '#000000' } = {}) {
  const out = [];
  const p = pen(g, out);
  values.map(valueOf).forEach((v, i) => {
    const m = meterOf(g, n, i);
    if (!v.used || !v.fresh || !m) return;
    const ground = patchUnderMeter(n.design) ? v.patch : null;
    const f = Math.max(0, Math.min(1, v.fraction));
    const own = ground ? readableOn(v.fill, ground) : v.fill;
    const colorIn = (z) => v.color || (z ? z.color : own);
    if (m.kind === 'blocks') {
      for (let k = 0; k < Math.round(f * BLOCKS); k++) {
        const [from, to] = blockPlace(BLOCKS, BLOCK_SHARE, k);
        stretch(p, m, from, to, colorIn(zoneAt(v.zones, (from + to) / 2)), { block: k });
      }
    } else if (f >= 0.002) {
      for (const [from, to, z] of zonePieces(v.zones, 0, f)) stretch(p, m, from, to, colorIn(z));
    }
    if (v.peak < 0) return;
    // The mark of its highest or lowest, across the meter.
    const at = Math.min(1, v.peak);
    const digits = c.digits || '#FFFFFF';
    const mark = ground ? readableOn(digits, ground) : digits;
    for (const [half, color, more] of [[2.25, ground || c.face || background, ground ? {} : { veil: 'face' }], [1.25, mark, {}]]) {
      if (m.kind === 'bar') {
        const y = p.y(m.y0 + (m.y1 - m.y0) * at);
        p.line(p.x(m.x - m.half - 2), y, p.x(m.x + m.half + 2), y, half, half, color, more);
      } else {
        p.moveTo(m.x, m.y);
        p.spoke(m.a0 + (m.a1 - m.a0) * at, m.inner - 2, m.outer + 2, half, half, color, more);
        p.moveTo(0, 0);
      }
    }
  });
  return out;
}

// The texts, as plateTexts() gives them. What is new in `what`: 'name' (the label without a unit), 'plain' (the number without its unit),
// 'degrees' (the same, with the ring of a temperature: "88°"), 'numberUnit' ("6100 rpm", or the label
// when it has no unit), 'line' ("Oil 96 °C") and 'labelPeak' (the label with the peak behind it).
export function partTexts(g, n) {
  const unit = g.r / PLATE_EDGE;
  const out = [];
  const add = (what, value, x, baseline, size, room, color, more = {}) => out.push({
    what, value, x: g.cx + x * unit, baseline: g.cy + baseline * unit, size: size * unit, room: room * unit, color, own: false, onPatch: true, ...more,
  });
  const own = { own: true };
  if (n.design === 'rings') {
    add('number', 0, 0, 4, 24, 90, 'digits');
    add('label', 0, 0, -20, 11, 76, 'label');
    add('line', 1, 0, 24, 12, 86, 'label', own);
  } else if (n.design === 'halves') {
    add('number', 0, 0, -6, 24, 108, 'label', own);
    add('labelPeak', 0, 0, -30, 11, 86, 'label');
    for (const [i, x] of [[1, -24], [2, 24]]) {
      add('degrees', i, x, 18, 14, 46, 'label', own);
      add('name', i, x, 34, 12, 44, 'label');
    }
  } else if (n.design === 'gear') {
    add('numberUnit', 0, 0, 42, 12, 80, 'label');
    add('plain', 1, 0, 18, 56, 104, 'label', own);
    add('labelPeak', 1, 0, -32, 11, 84, 'label');
  } else if (n.design === 'trio') {
    TRIO.forEach(([x, y], i) => {
      add('plain', i, x, y + 5, 14, 35, 'digits');
      add('name', i, x, y + 30, 12, i === 0 ? 60 : 46, 'label');
    });
  } else if (n.design === 'bars') {
    for (let i = 0; i < 3; i++) {
      add('plain', i, barAt(i), -48, 12, 31, 'digits');
      add('name', i, barAt(i), 47, 12, 32, 'label');
    }
  } else if (n.design === 'quarters') {
    add('number', 0, 0, 8, 24, 106, 'label', own);
    add('labelPeak', 0, 0, -40, 9, 74, 'label', { onPatch: false });
    for (let i = 1; i <= 4; i++) {
      const x = i === 1 || i === 4 ? -30 : 30;
      add('plain', i, x, i <= 2 ? -26 : 36, 13, 34, 'label', own);
      add('name', i, x, i <= 2 ? -14 : 24, 9, 30, 'label');
    }
  }
  return out;
}
