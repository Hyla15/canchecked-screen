// Shift lights (display.json "shiftLight"): eleven dots along the top edge of the screen.
// As the RPM rises they come on from the outside in, in pairs: three pairs of green, two
// pairs of orange, and last the red one in the middle. At the shift RPM all of them flash.
// Mirrors lib/dashcore/shift_light (tested with node: test/js/shift_light.test.mjs).

export const DOTS = 11;
export const STEPS = 6;
export const START_FRACTION = 0.8;   // the first pair comes on at 80 % of the shift RPM
export const RPM_MIN = 1000;
export const RPM_MAX = 20000;
export const RPM_DEFAULT = 6500;
export const COLORS = { green: '#00FF00', orange: '#FF8C00', red: '#FF0000' };

const ROUND_PITCH_DEG = 8;
const EDGE_GAP = 6;

// C's lround: halves away from zero (Math.round rounds -2.5 to -2).
const lround = (v) => Math.sign(v) * Math.round(Math.abs(v));

// As the firmware reads and writes it.
export function normalizeShiftLight(v) {
  const o = v && typeof v === 'object' ? v : {};
  const enabled = typeof o.enabled === 'number' ? o.enabled !== 0 : o.enabled === true;
  const rpm = typeof o.rpm === 'number' && Number.isFinite(o.rpm)
    ? lround(Math.max(RPM_MIN, Math.min(RPM_MAX, o.rpm))) : RPM_DEFAULT;
  return { enabled, rpm };
}

// The RPM at which step `step` comes on: 1 (outer green pair) .. STEPS (red); STEPS + 1 is
// the shift RPM itself, where everything flashes.
export function stepRpm(shiftRpm, step) {
  if (step > STEPS) return shiftRpm;
  const start = shiftRpm * START_FRACTION;
  return start + (Math.max(step, 1) - 1) * (shiftRpm - start) / STEPS;
}

// The step that lights dot `i` (0..DOTS-1, left to right).
export function dotStep(i) {
  return STEPS - Math.abs(i - Math.floor(DOTS / 2));
}

export function dotColor(i) {
  const step = dotStep(i);
  if (step >= STEPS) return COLORS.red;
  return step > 3 ? COLORS.orange : COLORS.green;
}

// Where the dots go on a screen { w, h, round }, left to right: { x, y, r } in pixels.
export function shiftLightDots(screen) {
  const w = screen.w;
  const h = screen.h;
  const cx = Math.trunc(w / 2);
  const cy = Math.trunc(h / 2);
  const middle = Math.floor(DOTS / 2);
  const radiusFor = (size, fraction) => Math.max(4, Math.min(16, lround(size * fraction)));
  const out = [];
  if (screen.round) {
    const R = Math.trunc(Math.min(w, h) / 2);
    const r = radiusFor(R, 0.05);
    const ring = R - r - EDGE_GAP;
    for (let i = 0; i < DOTS; i++) {
      const a = (i - middle) * ROUND_PITCH_DEG * Math.PI / 180;
      out.push({ x: cx + lround(ring * Math.sin(a)), y: cy - lround(ring * Math.cos(a)), r });
    }
    return out;
  }
  const r = radiusFor(Math.min(w, h), 0.025);
  const pitch = lround(r * 2.6);
  for (let i = 0; i < DOTS; i++) out.push({ x: cx + (i - middle) * pitch, y: EDGE_GAP + r, r });
  return out;
}

// What the Display tab says about the steps, e.g. for 6500:
// [{ color: 'green', from: 5200 }, { color: 'orange', from: 5850 }, { color: 'red', from: 6283 }, { color: 'flash', from: 6500 }]
export function stepSummary(shiftRpm) {
  return [
    { color: 'green', from: Math.round(stepRpm(shiftRpm, 1)) },
    { color: 'orange', from: Math.round(stepRpm(shiftRpm, 4)) },
    { color: 'red', from: Math.round(stepRpm(shiftRpm, 6)) },
    { color: 'flash', from: shiftRpm },
  ];
}
