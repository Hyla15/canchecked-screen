// The G-meter: where its ball, circles and texts go, as lib/dashcore/src/dashcore/g_meter.cpp. A ball on a
// plate that goes to where the car pushes you, with the way it came, the G-forces together as a number
// and the most there was in each direction. Its colours are those of the look "gmeter"
// (gauge_design.js). tools/panel_trace.mjs writes what this gives for the firmware's test.

import { PLATE_EDGE, pen } from './plate_pen.js';

export const RANGE = { min: 0.2, max: 4 };  // g at the outer circle
export const MAX_TRAIL = 10;                // seconds
export const G_METER = { range: 1, trail: 3, flip: false, peaks: true };

const clamp = (v, lo, hi, other) => (Number.isFinite(Number(v)) && v !== null && v !== '' ? Math.max(lo, Math.min(hi, Number(v))) : other);

// The settings of a G-meter as the firmware reads them.
export function gMeterOptions(it) {
  return {
    range: clamp(it.range, RANGE.min, RANGE.max, G_METER.range), trail: Math.round(clamp(it.trail, 0, MAX_TRAIL, G_METER.trail)),
    flip: typeof it.flip === 'boolean' ? it.flip : G_METER.flip, peaks: typeof it.peaks === 'boolean' ? it.peaks : G_METER.peaks,
  };
}

const CIRCLE = 60;
const SMALL_CIRCLE = 54;  // with the most of each direction around it
const PAST = 1.1;         // how far the ball goes, in outer circles
const BALL = 7;
const HALF_TRAIL = 1.5;
const CAPITAL = 0.36;     // half the height of a digit, of the size of a text

const circleOf = (o) => (o.peaks ? SMALL_CIRCLE : CIRCLE);

// Where the ball is, in the units of the plate. Past the outer circle it stops just outside of it.
export function ballPlace(o, lateral, longitudinal) {
  const r = circleOf(o);
  const to = ((o.flip ? 1 : -1) * r) / o.range;
  const p = { x: lateral * to, y: -longitudinal * to };
  const far = Math.hypot(p.x, p.y);
  const most = r * PAST;
  return far > most ? { x: (p.x * most) / far, y: (p.y * most) / far } : p;
}

// The places of the texts: the number, and with `peaks` the most the ball was up, right, down and left.
export function gMeterTexts(g, o) {
  const unit = g.r / PLATE_EDGE;
  const at = (x, baseline, size, room, color) => ({
    x: g.cx + x * unit, baseline: g.cy + baseline * unit, size: size * unit, room: room * unit, color,
  });
  const total = at(o.peaks ? 31 : 34, o.peaks ? 37 : 40, 14, 46, 'digits');
  const out = (SMALL_CIRCLE + 77) / 2;
  const size = 9.5;
  const beside = CAPITAL * size;
  return {
    total,
    up: at(0, -out + beside, size, 21, 'label'),
    right: at(out, beside, size, 21, 'label'),
    down: at(0, out + beside, size, 21, 'label'),
    left: at(-out, beside, size, 21, 'label'),
  };
}

// The plate, the circles and the cross.
export function gMeterDial(g, c, o) {
  const out = [];
  const p = pen(g, out);
  p.plate(c);
  const r = circleOf(o);
  p.line(p.x(-r), p.y(0), p.x(r), p.y(0), 0.5, 0.5, c.minor);
  p.line(p.x(0), p.y(-r), p.x(0), p.y(r), 0.5, 0.5, c.minor);
  p.arc(r / 2 + 0.5, r / 2 - 0.5, r / 2 - 0.5, 0, 360, c.minor);
  p.arc(r + 0.5, r - 0.5, r - 0.5, 0, 360, c.major);
  return out;
}

// The way of the ball, from the first place of `way` to the last, where it is now.
export function gMeterBall(g, c, way) {
  const out = [];
  if (!way.length) return out;
  const p = pen(g, out);
  for (let i = 0; i + 1 < way.length; i++) {
    const [a, b] = [way[i], way[i + 1]];
    p.line(p.x(a.x), p.y(a.y), p.x(b.x), p.y(b.y), HALF_TRAIL, HALF_TRAIL, c.fill);
    p.moveTo(a.x, a.y);
    p.disc(HALF_TRAIL, c.fill);  // a round corner
    p.moveTo(0, 0);
  }
  const last = way[way.length - 1];
  p.moveTo(last.x, last.y);
  p.disc(BALL, c.needle);
  return out;
}

// What a preview shows: the way of docs/gauge-designs.svg, through a right-hand bend and then braking, in
// parts of the range [to the right, forwards].
const SAMPLE = [[0, 0], [0.13, 0.27], [0.23, 0.5], [0.03, 0.4], [-0.23, 0.1], [-0.43, -0.2], [-0.63, -0.37]];

// The same for a trail of so many seconds, and the numbers that go with it.
export function gMeterSample(o) {
  const all = SAMPLE.map(([right, forwards]) => [right * o.range, forwards * o.range]);
  const shown = o.trail === 0 ? all.slice(-1) : all.slice(-Math.max(2, Math.min(all.length, o.trail + 3)));
  const [right, forwards] = all[all.length - 1];
  const most = (i, sign) => Math.max(...all.map((v) => v[i] * sign));
  const was = { right: most(0, 1), left: most(0, -1), forward: most(1, 1), back: most(1, -1) };
  return {
    way: shown.map(([a, b]) => ballPlace(o, a, b)),
    total: Math.hypot(right, forwards),
    // Which of them is up, right, down and left (dash::ballSides).
    ...(o.flip ? { up: was.forward, right: was.right, down: was.back, left: was.left } : { up: was.back, right: was.left, down: was.forward, left: was.right }),
  };
}
