// Shift lights (display.json "shiftLight") along the edge of the screen. As the RPM rises they
// come on in pairs from the outside in, the last one at the top: green, then orange, then red.
// At the shift RPM all of them flash. The settings are the shift RPM, how much of the edge they
// take (SHAPES) and what they look like (STYLES).
// Mirrors lib/dashcore/shift_light: test/fixtures/shift_lights.json (tools/shift_light_trace.mjs)
// holds what this gives, and the firmware's test compares itself with it.

export const START_FRACTION = 0.8;   // the first pair comes on at 80 % of the shift RPM
export const RPM_MIN = 1000;
export const RPM_MAX = 20000;
export const RPM_DEFAULT = 6500;
export const COLORS = { green: '#00FF00', orange: '#FF8C00', red: '#FF0000' };

// `count`: the lights, from the left end over the top to the right end, one of them in the middle.
// `degrees`: how much of a round screen they take.
export const SHAPES = [
  { value: 'top', label: 'Top', count: 11, degrees: 88 },
  { value: 'half', label: 'Half ring', count: 23, degrees: 180 },
  { value: 'ring', label: 'Full ring', count: 45, degrees: 360 },
];
export const STYLES = [
  { value: 'dots', label: 'Dots' },
  { value: 'solid', label: 'Solid' },
];

const EDGE_GAP = 6;  // from the edge to a dot

// C's lround: halves away from zero (Math.round rounds -2.5 to -2).
const lround = (v) => Math.sign(v) * Math.round(Math.abs(v));

const shapeOf = (cfg) => SHAPES.find((s) => s.value === cfg.shape) || SHAPES[0];

// As the firmware reads it, with everything filled in.
export function normalizeShiftLight(v) {
  const o = v && typeof v === 'object' ? v : {};
  const enabled = typeof o.enabled === 'number' ? o.enabled !== 0 : o.enabled === true;
  const rpm = typeof o.rpm === 'number' && Number.isFinite(o.rpm)
    ? lround(Math.max(RPM_MIN, Math.min(RPM_MAX, o.rpm))) : RPM_DEFAULT;
  const known = (list, value) => (list.find((x) => x.value === value) || list[0]).value;
  return { enabled, rpm, shape: known(SHAPES, o.shape), style: known(STYLES, o.style) };
}

// And as it writes it: the shape and the style only when they are not the first of their kind.
export function storedShiftLight(v) {
  const { shape, style, ...rest } = normalizeShiftLight(v);
  return {
    ...rest,
    ...(shape === SHAPES[0].value ? {} : { shape }),
    ...(style === STYLES[0].value ? {} : { style }),
  };
}

// The steps they come on in: a pair each, and last the one in the middle.
export const stepCount = (count) => (count + 1) / 2;

// The RPM at which step `step` of `steps` comes on: 1 (the outer pair) .. `steps` (the middle
// one); `steps` + 1 is the shift RPM itself, where everything flashes.
export function stepRpm(shiftRpm, step, steps) {
  if (step > steps) return shiftRpm;
  const start = shiftRpm * START_FRACTION;
  return start + (Math.max(step, 1) - 1) * (shiftRpm - start) / steps;
}

// The step that lights light `i` of `count`.
export function lightStep(i, count) {
  return stepCount(count) - Math.abs(i - Math.floor(count / 2));
}

// Green for the first half of the steps, then orange, red for the last sixth.
export function stepColor(step, steps) {
  const before = step - 1;
  if (before * 2 < steps) return COLORS.green;
  return before * 6 < steps * 5 ? COLORS.orange : COLORS.red;
}

function dotRadius({ w, h, round }) {
  const size = round ? Math.trunc(Math.min(w, h) / 2) * 0.05 : Math.min(w, h) * 0.025;
  return Math.max(4, Math.min(16, lround(size)));
}

// A rectangular screen: from one light to the next along a line `inset` pixels from its edge.
function edgePitch(shape, screen, inset) {
  if (shape.value === 'top') return lround(dotRadius(screen) * 2.6);
  const half = screen.w + screen.h - 4 * inset;  // from the middle of the top to that of the bottom
  return (shape.value === 'ring' ? 2 * half : half) / shape.count;
}

// The place `along` that line from the middle of the top, to the right (to the left when
// negative), from the middle of the screen's width and from its top.
function edgePlace(screen, inset, along) {
  const width = screen.w / 2 - inset;
  const height = screen.h - 2 * inset;
  const way = Math.abs(along);
  let x = way;
  let y = inset;
  if (way > width + height) {
    x = 2 * width + height - way;
    y = inset + height;
  } else if (way > width) {
    x = width;
    y = inset + way - width;
  }
  return { x: along < 0 ? -x : x, y };
}

// The dot of light `i`, counted from the middle one.
function dotAt(i, shape, screen) {
  const r = dotRadius(screen);
  const inset = EDGE_GAP + r;
  const cx = Math.trunc(screen.w / 2);
  if (!screen.round) {
    const at = edgePlace(screen, inset, i * edgePitch(shape, screen, inset));
    return { kind: 'disc', x: cx + lround(at.x), y: lround(at.y), r };
  }
  const a = i * shape.degrees / shape.count * Math.PI / 180;
  const ring = Math.trunc(Math.min(screen.w, screen.h) / 2) - inset;
  return { kind: 'disc', x: cx + lround(ring * Math.sin(a)), y: Math.trunc(screen.h / 2) - lround(ring * Math.cos(a)), r };
}

// Its piece of a solid band on a round screen: between two angles (degrees, 0 at the top).
function arcAt(i, shape, screen, band) {
  const pitch = shape.degrees / shape.count;
  const outer = Math.trunc(Math.min(screen.w, screen.h) / 2);
  return {
    kind: 'arc', cx: screen.w / 2, cy: screen.h / 2, inner: outer - band, outer, from: (i - 0.5) * pitch, to: (i + 0.5) * pitch,
  };
}

// And on a rectangular one: the part of the band from `from` to `to` pixels along the edge, from
// the middle of the top to the right, or to the left. A piece around a corner is two boxes.
function boxesAt(screen, band, from, to, left) {
  const { w, h } = screen;
  const half = Math.trunc(w / 2);
  const out = [];
  const side = (start, length, box) => {
    const a = Math.max(from - start, 0);
    const n = Math.min(to - start, length) - a;
    if (n <= 0) return;
    const b = box(a, n);
    out.push({ kind: 'box', ...b, x: left ? w - b.x - b.w : b.x });
  };
  side(0, half, (at, n) => ({ x: half + at, y: 0, w: n, h: band }));
  side(half, h, (at, n) => ({ x: w - band, y: at, w: band, h: n }));
  side(half + h, half, (at, n) => ({ x: w - at - n, y: h - band, w: n, h: band }));
  return out;
}

// Where the lights go on a screen { w, h, round }, in its pixels: { light, step, color, kind, ... },
// a disc (x, y, r), an arc (cx, cy, inner, outer, from, to) or a box (x, y, w, h). One for each
// light, but two for a piece of a solid band around a corner of a rectangular screen, or in the
// middle of its top.
export function shiftLamps(cfg, screen) {
  const { style, ...rest } = normalizeShiftLight(cfg);
  const shape = shapeOf(rest);
  const band = lround(dotRadius(screen) * 1.5);
  const out = [];
  for (let light = 0; light < shape.count; light++) {
    const i = light - Math.floor(shape.count / 2);
    const step = lightStep(light, shape.count);
    const lamp = { light, step, color: stepColor(step, stepCount(shape.count)) };
    if (style === 'dots') {
      out.push({ ...lamp, ...dotAt(i, shape, screen) });
    } else if (screen.round) {
      out.push({ ...lamp, ...arcAt(i, shape, screen, band) });
    } else {
      const pitch = edgePitch(shape, screen, 0);
      const from = lround(Math.max(0, (Math.abs(i) - 0.5) * pitch));
      const to = lround((Math.abs(i) + 0.5) * pitch);
      const boxes = [...(i <= 0 ? boxesAt(screen, band, from, to, true) : []), ...(i >= 0 ? boxesAt(screen, band, from, to, false) : [])];
      out.push(...boxes.map((b) => ({ ...lamp, ...b })));
    }
  }
  return out;
}

// What the Display tab says about the steps, e.g. for 6500 and the lights at the top:
// [{ color: 'green', from: 5200 }, { color: 'orange', from: 5850 }, { color: 'red', from: 6283 }, { color: 'flash', from: 6500 }]
export function stepSummary(cfg) {
  const { rpm, shape } = normalizeShiftLight(cfg);
  const steps = stepCount(shapeOf({ shape }).count);
  const out = [];
  for (let step = 1; step <= steps; step++) {
    const color = Object.keys(COLORS).find((name) => COLORS[name] === stepColor(step, steps));
    if (!out.some((s) => s.color === color)) out.push({ color, from: Math.round(stepRpm(rpm, step, steps)) });
  }
  return [...out, { color: 'flash', from: rpm }];
}
