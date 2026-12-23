// How a correction map looks on a page: where everything goes, the colours of its cells and their
// numbers, as lib/dashcore/src/dashcore/map_panel.cpp. Its colours are those of the look "map"
// (gauge_design.js). tools/map_trace.mjs writes what this gives for the firmware's test.

import { mixColor } from './color.js';
import { gaugeGeometry } from './gauge.js';
import { PLATE_EDGE } from './plate_pen.js';
import { cellFactor, cellMeasured, STOICH_PETROL } from './correction_map.js';

export const MIN_WIDE_MAP = { w: 100, h: 80 };

const EM = 2.3;        // how wide the numbers in the cells are: "1.05", "+12", "14.7"
const APART = 4;       // pixels in a cell that stay free next to its number: two beside each other are not one
const READABLE = 15;   // pixels: a number in a cell that can still be read while driving
const LEAST = 6;       // and one that someone asked for anyway
const DIGIT = 0.56;    // how wide a digit is
const STEPS = 8;       // of the colours, on each side: rich below 0, lean above
const SHARE = [0.35, 0.55, 0.8, 1];  // of its colour that a cell with few readings has

const every = (size, cell) => (cell > 0 ? Math.max(1, Math.ceil(size / cell)) : 1);

/** Where everything goes, in pixels of the item, with `columns` x `rows` cells; null without room for it. */
export function mapPanelPlace(w, h, o, columns, rows) {
  let plate; let left; let right; let top; let bottom; let number = null; let label; let unit;
  const big = o.bigNumber;
  if (o.wide) {
    if (w < MIN_WIDE_MAP.w || h < MIN_WIDE_MAP.h) return null;
    unit = Math.min(w / 150, h / 120);
    plate = { cx: w / 2, cy: h / 2, r: unit * PLATE_EDGE };
    const edge = 5 * unit;
    const room = w / 2 - 2 * edge;
    [left, right, top, bottom] = [edge + 15 * unit, w - edge, (big ? 26 : 15) * unit, h - edge - 7 * unit];
    label = { x: edge + room / 2, baseline: (big ? 17 : 11) * unit, size: 9 * unit, room, color: 'label' };
    if (big) number = { x: w - edge - room / 2, baseline: 20.5 * unit, size: 20 * unit, room, color: 'digits' };
  } else {
    plate = gaugeGeometry(w, h, 'both', { design: 'map' });
    if (!plate.valid) return null;
    const { cx, cy } = plate;
    unit = plate.r / PLATE_EDGE;
    left = cx - (big ? 41 : 46) * unit;
    right = cx + (big ? 51 : 54) * unit;
    top = cy - (big ? 47 : 54) * unit;
    bottom = cy + (big ? 45 : 46) * unit;
    label = { x: cx, baseline: cy + (big ? 63 : 64) * unit, size: 8 * unit, room: 80 * unit, color: 'label' };
    if (big) number = { x: cx, baseline: cy - 52 * unit, size: 22 * unit, room: 66 * unit, color: 'digits' };
  }
  const cellW = Math.floor((right - left) / columns);
  const cellH = Math.floor((bottom - top) / rows);
  if (cellW < 3 || cellH < 3) return null;
  const least = Math.min(cellW, cellH);
  const gap = least >= 20 ? 2 : 1;
  const axisSize = Math.max(LEAST, 6 * unit);
  const size = Math.min(0.5 * cellH, (cellW - gap - APART) / EM);
  const cellSize = o.numbers !== 'off' && size >= (o.numbers === 'on' ? LEAST : READABLE) ? Math.min(size, 14 * unit) : 0;
  return {
    plate, size: o.wide ? { w, h } : null, columns, rows, cellW, cellH, gap, axisSize, cellSize, number, label,
    everyColumn: every(axisSize * (4 * DIGIT + 0.2), cellW), everyRow: every(axisSize, cellH),
    dot: Math.max(2, Math.min(5 * unit, 0.24 * least)),
    grid: { x: Math.round((left + right - cellW * columns) / 2), y: Math.round((top + bottom - cellH * rows) / 2), w: cellW * columns, h: cellH * rows },
  };
}

/** How far a cell is from good (-8 all rich, 8 all lean) and how sure that is, 0 to 3. */
export function mapTone(off, span, count) {
  return {
    off: Math.max(-STEPS, Math.min(STEPS, Math.floor(off * 100 / span * STEPS + 0.5))) + 0,
    sure: count < 10 ? 0 : (count < 30 ? 1 : (count < 100 ? 2 : 3)),
  };
}

/** The colour of a cell with that tone, in the look's colours `c`, over `behind`. */
export function mapColor(c, behind, tone) {
  const color = mixColor(c.fill, tone.off < 0 ? c.low : c.high, Math.abs(tone.off) / STEPS);
  return tone.sure >= SHARE.length - 1 ? color : mixColor(c.track || c.face || behind, color, SHARE[tone.sure]);
}

/** What a cell looks like: its tone, or null when there is nothing to tell. */
export function cellTone(cell, o, measuredUnit = '') {
  const factor = cellFactor(cell);
  const measured = cellMeasured(cell);
  if (measured === null || (factor === null && o.shows !== 'measured')) return null;
  const good = o.goodAt ?? (measuredUnit === 'lambda' ? 1 : STOICH_PETROL);
  const off = (factor ?? measured / good) - 1;
  return mapTone(off, o.span, factor !== null && o.shows !== 'measured' ? cell.corrected : cell.count);
}

/**
 * Readings as after a drive, for a preview of `columns` x `rows` cells, around `good`: { cells, x, y }, with the
 * place of the engine in cells. Some have many, some a few and some none.
 */
export function sampleMap(columns, rows, good) {
  const cells = Array.from({ length: columns * rows }, (_, i) => {
    const [x, y] = [(i % columns) / (columns - 1), Math.floor(i / columns) / (rows - 1)];
    const far = Math.abs(x - y);
    if (far > 0.68) return { count: 0, sum: 0, corrected: 0, correction: 0 };
    const count = Math.round(140 * (1 - far) ** 4) + 3;
    const factor = 1 + 0.085 * Math.sin(5 * x + 0.6) * Math.cos(4 * y - 0.4);
    return { count, sum: Math.round(good * factor * 1000) * count, corrected: count, correction: Math.round(factor * 10000) * count };
  });
  return { cells, x: Math.floor(0.62 * columns) + 0.2, y: Math.floor(0.55 * rows) - 0.15 };
}

/** A point of an axis: no more decimals than it needs. */
export function pointText(value) {
  const v = Math.fround(value);
  const size = Math.abs(v);
  const s = v.toFixed(size >= 100 ? 0 : (size >= 10 ? 1 : 2));
  const short = s.includes('.') ? s.replace(/\.?0+$/, '') : s;
  return short === '-0' ? '0' : short;
}
