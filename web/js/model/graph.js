// A graph of a value over the last seconds: where everything goes, its scale and its shapes, as
// lib/dashcore/src/dashcore/graph.cpp and graph_log.cpp. Its colours are those of the look "graph"
// (gauge_design.js). tools/panel_trace.mjs writes what this gives for the firmware's test.

import { gaugeGeometry } from './gauge.js';
import { PLATE_EDGE, pen } from './plate_pen.js';

export const GRAPH_SECONDS = { min: 10, max: 60 };
export const GRAPH = { seconds: 30, wide: false };
export const MIN_WIDE = { w: 90, h: 60 };

const NUMBERS = ['min', 'max', 'helpAt'];

// The settings of a graph as the firmware reads them.
export function graphOptions(it) {
  const seconds = Number(it.seconds ?? GRAPH.seconds);
  const out = {
    seconds: Number.isFinite(seconds) ? Math.round(Math.max(GRAPH_SECONDS.min, Math.min(GRAPH_SECONDS.max, seconds))) : GRAPH.seconds,
    wide: typeof it.wide === 'boolean' ? it.wide : GRAPH.wide,
  };
  for (const k of NUMBERS) if (Number.isFinite(it[k])) out[k] = it[k];
  if (out.min >= out.max) { delete out.min; delete out.max; }
  if (it.helpKey && typeof it.helpKey === 'string') out.helpKey = it.helpKey;
  return out;
}

const EDGE = 6;        // of a rectangular plate, around what is on it
const COLUMN_MS = 66;  // a column takes two updates of the screen, or more
const HALF_LINE = { thin: 1, normal: 1.5, thick: 2.5 };

// Where everything goes, in pixels of the item; null without room for it.
export function graphPlace(w, h, o, look = {}) {
  let plate;
  let left; let right; let top; let bottom; let number; let label; let unit;
  if (o.wide) {
    if (w < MIN_WIDE.w || h < MIN_WIDE.h) return null;
    unit = Math.min(w / 150, h / 100);
    plate = { cx: w / 2, cy: h / 2, r: unit * PLATE_EDGE };
    const edge = EDGE * unit;
    const room = w / 2 - 2 * edge;
    [left, right, top, bottom] = [edge, w - edge, 32 * unit, h - edge];
    label = { x: edge + room / 2, baseline: 21 * unit, size: 12 * unit, room, color: 'label' };
    number = { x: w - edge - room / 2, baseline: 25 * unit, size: 24 * unit, room, color: 'digits' };
  } else {
    plate = gaugeGeometry(w, h, 'both', { design: 'graph' });
    if (!plate.valid) return null;
    unit = plate.r / PLATE_EDGE;
    [left, right, top, bottom] = [plate.cx - 67 * unit, plate.cx + 67 * unit, plate.cy - 24 * unit, plate.cy + 34 * unit];
    number = { x: plate.cx, baseline: plate.cy - 34 * unit, size: 24 * unit, room: 92 * unit, color: 'digits' };
    label = { x: plate.cx, baseline: plate.cy + 52 * unit, size: 12 * unit, room: 86 * unit, color: 'label' };
  }
  const width = Math.floor(right - left);
  const columnPx = Math.max(2, Math.ceil((width * COLUMN_MS) / (o.seconds * 1000)));
  const columns = Math.floor(width / columnPx);
  const plotW = columns * columnPx;
  const y = Math.round(top);
  return {
    plate, size: o.wide ? { w, h } : null, columnPx, columns, half: Math.max(0.75, (HALF_LINE[look.band] ?? HALF_LINE.normal) * unit), number, label,
    plot: { x: Math.round((left + right) / 2 - plotW / 2), y, w: plotW, h: Math.round(bottom) - y },
  };
}

// The plate.
export function graphDial(g, c) {
  const out = [];
  const p = pen(g.plate, out);
  if (!g.size) {
    p.plate(c);
    return out;
  }
  const unit = g.plate.r / PLATE_EDGE;
  const { w, h } = g.size;
  if (c.face) p.line(0, h / 2, w, h / 2, h / 2 / unit, h / 2 / unit, c.face, { veil: 'face', plate: true });
  if (!c.rim) return out;
  const half = Math.max(1, Math.round(unit));  // whole pixels: an even thickness
  const t = half / unit;
  p.line(0, half, w, half, t, t, c.rim);
  p.line(0, h - half, w, h - half, t, t, c.rim);
  p.line(half, 2 * half, half, h - 2 * half, t, t, c.rim);
  p.line(w - half, 2 * half, w - half, h - 2 * half, t, t, c.rim);
  return out;
}

// The dashed line, at `fraction` of the height of the plot; nothing for one that is off the scale.
export function graphHelp(g, c, fraction) {
  const out = [];
  if (!Number.isFinite(fraction) || fraction < -0.001 || fraction > 1.001) return out;
  const p = pen(g.plate, out);
  const unit = g.plate.r / PLATE_EDGE;
  const dash = 4 * unit;
  const y = g.plot.y + g.plot.h - fraction * g.plot.h;
  const half = Math.max(0.5, 0.5 * unit) / unit;
  const end = g.plot.x + g.plot.w;
  for (let x = g.plot.x; x < end; x += 2 * dash) p.line(x, y, Math.min(end, x + dash), y, half, half, c.major);
  return out;
}

const ROOM = 0.08;  // above and below, of what there is
const PARTS = 5;    // of the scale, at least, in round steps

// The smallest of 1, 2 and 5 times a power of ten that is `v` or more.
function roundStep(v) {
  const ten = 10 ** Math.floor(Math.log10(v));
  return ([1, 2, 5].find((by) => by * ten >= v * (1 - 1e-6)) || 10) * ten;
}

// The scale of a graph without one of its own: around what there is, between round numbers, and at least
// `least` high.
export function graphScale(lowest, highest, least) {
  let [low, high] = [lowest, highest];
  const most = Math.max(least, Math.abs(low) * 1e-4, 1e-6);
  if (high - low < most) {
    const middle = (low + high) / 2;
    [low, high] = [middle - most / 2, middle + most / 2];
  }
  const room = (high - low) * ROOM;
  const step = roundStep((high - low) / PARTS);
  const s = { min: Math.floor((low - room) / step + 1e-6) * step, max: Math.ceil((high + room) / step - 1e-6) * step };
  // Not past 0 for something that does not get there: no RPM below 0.
  if (lowest >= 0) s.min = Math.max(0, s.min);
  if (highest <= 0) s.max = Math.min(0, s.max);
  if (!(s.max > s.min)) s.max = s.min + step;
  return s;
}

// The line of docs/gauge-designs.svg, as parts of the height of its waves.
const WAVE = [8, 12, 6, 16, -2, -16, -12, -6, -10, -2, -5, -1].map((v) => v / 16);

// What a preview shows of a value with the gauge scale `gauge`: its line as parts of the height of the
// plot, the dashed line, and the number at the end. Every number in the unit that is shown.
export function graphSample(o, gauge) {
  const from = Number.isFinite(o.min) ? o.min : gauge.min;
  const to = Number.isFinite(o.max) ? o.max : gauge.max;
  const range = to > from ? to - from : 1;
  const middle = from + 0.55 * range;
  const values = WAVE.map((v) => middle + v * 0.12 * range);
  const help = Number.isFinite(o.helpAt) ? o.helpAt : (o.helpKey ? middle : NaN);
  const all = Number.isFinite(help) ? [...values, help] : values;
  const auto = graphScale(Math.min(...all), Math.max(...all), (gauge.max - gauge.min) / 10);
  const scale = { min: Number.isFinite(o.min) ? o.min : auto.min, max: Number.isFinite(o.max) ? o.max : auto.max };
  const at = (v) => (v - scale.min) / ((scale.max - scale.min) || 1);
  return { line: values.map((v) => Math.max(0, Math.min(1, at(v)))), help: at(help), number: values[values.length - 1] };
}
