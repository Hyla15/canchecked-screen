// A page laid out by hand (layout "custom"): where each value, the CAN status line, the clock,
// the dividing lines, the G-meter, the graphs, the correction maps, the texts, the icons and the pictures go, in screen pixels. Plain data and pure functions; the editor is
// pages/layout_editor.js.
//
// Two modes:
//  - easy: moves and sizes snap to a grid, items never overlap and stay inside the
//    visible area (inside the circle on a round screen);
//  - free: any position and size, items may overlap (later items are drawn on top).
// The firmware draws what is stored either way (lib/dashcore custom_layout.h).
//
// A line runs along its longer side; the other side is its thickness. In easy mode its middle lies
// on a grid line or halfway between two items that are close together, and it is as long as there is
// room; it may cross other lines and stick out of the round screen, which cuts it off.

import { mapOptions } from './correction_map.js';
import { gMeterOptions } from './g_meter.js';
import { MIN_WIDE, graphOptions } from './graph.js';
import { ART_TYPES, artOptions, hasArt } from './item_art.js';
import { MIN_WIDE_MAP } from './map_panel.js';
import { PANEL_IDS, gaugeGeometry, hasDial, normalizeStyle } from './gauge.js';
import { storedLook, storedPanelLook } from './gauge_design.js';
import { fitKey, fitParts, keysOf, normalizeParts } from './gauge_values.js';
import { normalizeAlign } from './label_align.js';

export const CUSTOM_ID = 'custom';
export const MAX_ITEMS = 12;          // as the firmware (kMaxCustomItems): values, status and clock together
// The other kinds have a limit of their own (customItemLimit()).
export const MAX_OF = { line: 12, gmeter: 1, graph: 4, map: 2, text: 8, icon: 8, picture: 4 };
export const LINE_THICKNESS = { min: 2, max: 20 };  // even
export const LINE_COLOR = '#808080';
const LINE_MIN_LENGTH = 24;
const LINE_CELLS = 12;                // the length of a new line, in grid cells
export const GRID = 24;               // easy mode: grid lines per side
export const EDGE = 2;                // kept free at the screen edge (pixel shift)
export const MIN_SIZE = {
  easy: { value: { w: 60, h: 40 }, status: { w: 60, h: 18 }, clock: { w: 60, h: 24 }, gmeter: { w: 96, h: 96 }, graph: { w: 96, h: 96 }, wideGraph: { w: 96, h: 64 }, map: { w: 116, h: 116 }, wideMap: { w: 116, h: 96 }, text: { w: 36, h: 18 }, icon: { w: 24, h: 24 }, picture: { w: 24, h: 24 } },
  free: { value: { w: 32, h: 24 }, status: { w: 32, h: 16 }, clock: { w: 32, h: 16 }, gmeter: { w: 76, h: 76 }, graph: { w: 76, h: 76 }, wideGraph: MIN_WIDE, map: { w: 76, h: 76 }, wideMap: MIN_WIDE_MAP, text: { w: 16, h: 16 }, icon: { w: 16, h: 16 }, picture: { w: 16, h: 16 } },
};
export const DEFAULT_SIZE = {  // in grid cells
  value: [8, 4], big: [14, 7], gauge: [9, 9], status: [10, 2], clock: [8, 3], gmeter: [12, 12], graph: [12, 12], wideGraph: [16, 7], map: [16, 16], wideMap: [16, 13],
  text: [8, 2], icon: [4, 4], picture: [8, 8],
};

// Items of which a page has at most one (as the firmware).
const SINGLE = new Set(['status', 'clock', 'gmeter']);
const TYPES = new Set(['value', 'status', 'clock', 'line', 'gmeter', 'graph', 'map', ...ART_TYPES]);
const WIDE = { graph: 'wideGraph', map: 'wideMap' };
const sizeKind = (item) => (item.wide && WIDE[item.type]) || (item.type in MIN_SIZE.easy ? item.type : 'value');

const even = (v) => Math.round(v / 2) * 2;

export const isLine = (item) => item.type === 'line';
export const isArt = (item) => ART_TYPES.includes(item.type);
export const isVertical = (line) => line.h > line.w;
export const thicknessOf = (line) => Math.min(line.w, line.h);

// A line's rect with a thickness it can have (as the firmware's lineRect).
function lineRect(r, thickness = thicknessOf(r)) {
  const t = Math.max(LINE_THICKNESS.min, Math.min(LINE_THICKNESS.max, even(thickness)));
  return isVertical(r) ? { ...r, w: t } : { ...r, h: t };
}

// Where a line starts that has its middle on `middle`: an even place, at most one pixel off, and
// the same middle again for every thickness (as the firmware).
const lineStart = (middle, thickness) => 2 * Math.floor(middle / 2) - 2 * Math.floor(thickness / 4);

// The middle of a line, across it.
const lineMiddle = (r) => (isVertical(r) ? r.x + r.w / 2 : r.y + r.h / 2);

// `line` in another thickness, its middle where it was (or as near as the screen allows).
export function withThickness(line, thickness, c) {
  const r = lineRect(line, thickness);
  const at = lineStart(lineMiddle(line), thicknessOf(r));
  const next = isVertical(line) ? { ...r, x: at } : { ...r, y: at };
  return { ...next, ...clampFree(next, c, next) };
}

// A line to add: as thick as the last one on the page and in its colour.
export function newLine(c, vertical) {
  const last = c.items.filter(isLine).pop();
  const thickness = last ? thicknessOf(last) : 4;
  const length = LINE_MIN_LENGTH;  // defaultRect gives it a length on the grid
  return { type: 'line', w: vertical ? thickness : length, h: vertical ? length : thickness, color: last ? last.color : LINE_COLOR };
}

export function emptyCustom(screen) {
  return { mode: 'easy', w: screen.w, h: screen.h, items: [] };
}

// An item as the firmware writes it, so a saved page compares equal to the draft.
export function normalizeItem(it) {
  const rect = { x: Math.round(Number(it.x) || 0), y: Math.round(Number(it.y) || 0), w: Math.round(Number(it.w) || 0), h: Math.round(Number(it.h) || 0) };
  if (it.type === 'status') return { type: 'status', ...rect };
  if (it.type === 'clock') return { type: 'clock', ...rect, seconds: !!it.seconds, hour12: !!it.hour12 };
  if (isLine(it)) {
    return { type: 'line', ...lineRect(rect), color: /^#[0-9a-f]{6}$/i.test(it.color) ? it.color.toUpperCase() : LINE_COLOR };
  }
  if (it.type === 'gmeter') {
    const own = storedPanelLook(it.look, 'gmeter');
    return { type: 'gmeter', ...rect, ...gMeterOptions(it), ...(own ? { look: own } : {}) };
  }
  if (it.type === 'graph') {
    const own = storedPanelLook(it.look, 'graph');
    return { type: 'graph', key: String(it.key || ''), ...rect, ...graphOptions(it), ...(own ? { look: own } : {}) };
  }
  if (it.type === 'map') {
    const own = storedPanelLook(it.look, 'map');
    return { type: 'map', ...rect, ...mapOptions(it), ...(own ? { look: own } : {}) };
  }
  if (isArt(it)) return { type: it.type, ...rect, ...artOptions(it) };
  const barMin = Number(it.barMin);
  const barMax = Number(it.barMax);
  const style = normalizeStyle(it.style);
  const labelAlign = normalizeAlign(it.labelAlign);
  // A gauge's own look (design, colours); none: the default look of the Display tab.
  const known = it.look && PANEL_IDS.includes(it.look.design) ? { ...it.look, design: 'classic' } : it.look;
  const look = known && typeof known === 'object' ? storedLook(known) || { design: 'classic' } : null;
  // Where the zones and the middle of a design are, in the value's own unit; none: automatic.
  const limits = Object.fromEntries(['zoneLow', 'zoneHigh', 'middle'].filter((k) => Number.isFinite(it[k])).map((k) => [k, it[k]]));
  const parts = normalizeParts(it.parts, look);  // the values of a design with more than one
  return {
    type: 'value', key: String(it.key || ''), ...rect, ...(style === 'number' ? {} : { style }),
    ...(labelAlign === 'center' ? {} : { labelAlign }), ...(look ? { look } : {}), ...limits, ...(parts.length ? { parts } : {}),
    big: !!it.big, bar: !!it.bar, barMin: Number.isFinite(barMin) ? barMin : 0, barMax: Number.isFinite(barMax) ? barMax : 7500,
  };
}

export function normalizeCustom(c, screen) {
  // As the firmware: a canvas size outside 1..2048 means the screen's own pixels.
  const sized = c && c.w > 0 && c.h > 0 && c.w <= 2048 && c.h <= 2048;
  const out = {
    mode: c && c.mode === 'free' ? 'free' : 'easy',
    w: sized ? Math.round(c.w) : screen.w,
    h: sized ? Math.round(c.h) : screen.h,
    items: [],
  };
  const seen = new Set();
  for (const it of (c && c.items) || []) {
    if (it.type !== undefined && !TYPES.has(it.type)) continue;
    if (isFull(out, it)) continue;
    const n = normalizeItem(it);
    if (isLine(n) ? Math.max(n.w, n.h) < 16 : n.w < 16 || n.h < 16) continue;
    if ((n.type === 'value' || n.type === 'graph') && !n.key) continue;
    if (isArt(n) && !hasArt(n)) continue;
    if (SINGLE.has(n.type) && seen.has(n.type)) continue;
    seen.add(n.type);
    out.items.push(n);
  }
  return out;
}

// Whether there is no room in the list for another item like `item`.
export function isFull(c, item) {
  const { type = 'value' } = item;
  if (type in MAX_OF) return c.items.filter((it) => it.type === type).length >= MAX_OF[type];
  return c.items.filter((it) => !(it.type in MAX_OF)).length >= MAX_ITEMS;
}

// Positions of the grid lines along a side of `size` pixels (even).
export function gridLines(size) {
  const lines = [];
  for (let i = 0; i <= GRID; i++) lines.push(even((i * size) / GRID));
  return lines;
}

export function snap(v, lines) {
  let best = lines[0];
  for (const l of lines) if (Math.abs(l - v) < Math.abs(best - v)) best = l;
  return best;
}

export function cell(c) {
  return { w: c.w / GRID, h: c.h / GRID };
}

export function overlaps(a, b) {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

// Whether two items are in each other's way. A line only when it runs through an item: along the
// edge of one is where it belongs, half over it. Lines may cross, but not lie on each other.
export function inTheWay(a, b) {
  if (isLine(a) && isLine(b)) {
    return isVertical(a) === isVertical(b) && overlaps(a, b)
      && Math.abs(lineMiddle(a) - lineMiddle(b)) * 2 < Math.max(thicknessOf(a), thicknessOf(b));
  }
  if (isLine(b)) return inTheWay(b, a);
  if (!isLine(a)) return overlaps(a, b);
  const middle = lineMiddle(a);
  const core = isVertical(a) ? { ...a, x: middle, w: 0 } : { ...a, y: middle, h: 0 };
  return overlaps(core, { x: b.x + EDGE, y: b.y + EDGE, w: b.w - 2 * EDGE, h: b.h - 2 * EDGE });
}

// The circle that a gauge with a round dial of its own look stays in, a G-meter, a round graph or a round map; or null: there is
// nothing to see in the corners of its place.
function dialCircle(it) {
  let g;
  if (it.type === 'gmeter') g = gaugeGeometry(it.w, it.h, 'both', { design: 'gmeter' });
  else if (it.type in WIDE && !it.wide) g = gaugeGeometry(it.w, it.h, 'both', { design: it.type });
  else if (it.type === 'value' && it.look && hasDial(it.style)) g = gaugeGeometry(it.w, it.h, it.style, it.look);
  else return null;
  return g.valid && !g.half ? { x: it.x + g.cx, y: it.y + g.cy, r: g.r } : null;
}

// Fully visible: inside the screen with EDGE to spare, and inside the circle when round (of a round
// dial, the dial). A line: at least its middle is, the round screen may cut off its ends.
export function visible(r, c, round) {
  if (isLine(r)) {
    if (r.x < 0 || r.y < 0 || r.x + r.w > c.w || r.y + r.h > c.h) return false;
    return !round || Math.hypot(r.x + (r.w - c.w) / 2, r.y + (r.h - c.h) / 2) < Math.min(c.w, c.h) / 2 - EDGE;
  }
  if (r.x < EDGE || r.y < EDGE || r.x + r.w > c.w - EDGE || r.y + r.h > c.h - EDGE) return false;
  if (!round) return true;
  const cx = c.w / 2;
  const cy = c.h / 2;
  const rad = Math.min(c.w, c.h) / 2 - EDGE;
  const dial = dialCircle(r);
  if (dial) return Math.hypot(dial.x - cx, dial.y - cy) + dial.r <= rad;
  for (const x of [r.x, r.x + r.w]) {
    for (const y of [r.y, r.y + r.h]) {
      if ((x - cx) ** 2 + (y - cy) ** 2 > rad * rad) return false;
    }
  }
  return true;
}

export function minSize(mode, item) {
  if (isLine(item)) {
    const t = thicknessOf(item);
    return isVertical(item) ? { w: t, h: LINE_MIN_LENGTH } : { w: LINE_MIN_LENGTH, h: t };
  }
  return MIN_SIZE[mode === 'free' ? 'free' : 'easy'][sizeKind(item)];
}

// Whether `rect` is a valid place for item `index` (-1: a new item) in easy mode.
export function fitsEasy(c, index, rect, round, item) {
  const it = { ...(item || c.items[index]), ...rect };
  const min = minSize('easy', it);
  if (rect.w < min.w || rect.h < min.h) return false;
  if (!visible(it, c, round)) return false;
  return c.items.every((other, j) => j === index || !inTheWay(it, other));
}

// What is wrong per item: overlapping items, not fully visible, smaller than easy mode allows.
export function problems(c, round) {
  return c.items.map((it, i) => ({
    overlap: c.items.map((o, j) => (j !== i && inTheWay(it, o) ? j : -1)).filter((j) => j >= 0),
    hidden: !visible(it, c, round),
    small: it.w < minSize('easy', it).w || it.h < minSize('easy', it).h,
  }));
}

export function hasProblems(c, round) {
  return problems(c, round).some((p) => p.overlap.length || p.hidden || p.small);
}

// Free mode: inside the screen (not necessarily the circle), at least the minimum size,
// even numbers.
export function clampFree(rect, c, item) {
  const min = minSize('free', item);
  let w = Math.max(min.w, Math.min(c.w, even(rect.w)));
  let h = Math.max(min.h, Math.min(c.h, even(rect.h)));
  const x = Math.max(0, Math.min(c.w - w, even(rect.x)));
  const y = Math.max(0, Math.min(c.h - h, even(rect.y)));
  w = Math.min(w, c.w - x);
  h = Math.min(h, c.h - y);
  return { x, y, w, h };
}

// Easy mode: where the middle of a line can be, across it: on the grid lines, and halfway between
// two items less than a cell apart, instead of the grid lines beside that.
function lineStops(c, vertical) {
  const [at, size, side] = vertical ? ['x', 'w', c.w] : ['y', 'h', c.h];
  const items = c.items.filter((it) => !isLine(it));
  const between = new Set();
  for (const a of items) {
    for (const b of items) {
      const gap = b[at] - (a[at] + a[size]);
      if (gap >= 0 && gap < side / GRID) between.add(b[at] - gap / 2);
    }
  }
  const middles = [...between];
  return [...gridLines(side).filter((g) => middles.every((m) => Math.abs(g - m) >= side / GRID / 2)), ...middles];
}

// The rect of a line from `from`, `length` long, with its middle on `middle`.
function lineAt(from, length, middle, vertical, thickness) {
  const start = lineStart(middle, thickness);
  return vertical ? { x: start, y: from, w: thickness, h: length } : { x: from, y: start, w: length, h: thickness };
}

// The rect after dragging by (dx, dy) in canvas pixels.
export function moved(start, dx, dy, c, mode, item) {
  const to = { x: start.x + dx, y: start.y + dy, w: start.w, h: start.h };
  if (mode === 'free') return clampFree(to, c, item);
  if (isLine(item)) {
    const vertical = isVertical(to);
    const from = vertical ? snap(to.y, gridLines(c.h)) : snap(to.x, gridLines(c.w));
    return lineAt(from, Math.max(to.w, to.h), snap(lineMiddle(to), lineStops(c, vertical)), vertical, thicknessOf(to));
  }
  return { ...to, x: snap(to.x, gridLines(c.w)), y: snap(to.y, gridLines(c.h)) };
}

// Where an item is dragged to resize it: at its corners, a line at its two ends.
export function handlesOf(item) {
  if (!isLine(item)) return ['nw', 'ne', 'sw', 'se'];
  return isVertical(item) ? ['n', 's'] : ['w', 'e'];
}

// The rect after dragging the handle `corner` by (dx, dy).
export function resized(start, corner, dx, dy, c, mode, item) {
  const min = minSize(mode, item);
  let x0 = start.x;
  let y0 = start.y;
  let x1 = start.x + start.w;
  let y1 = start.y + start.h;
  const xs = gridLines(c.w);
  const ys = gridLines(c.h);
  const fx = (v) => (mode === 'free' ? even(v) : snap(v, xs));
  const fy = (v) => (mode === 'free' ? even(v) : snap(v, ys));
  if (corner.includes('w')) x0 = Math.min(fx(start.x + dx), x1 - min.w);
  if (corner.includes('e')) x1 = Math.max(fx(start.x + start.w + dx), x0 + min.w);
  if (corner.includes('n')) y0 = Math.min(fy(start.y + dy), y1 - min.h);
  if (corner.includes('s')) y1 = Math.max(fy(start.y + start.h + dy), y0 + min.h);
  const r = { x: x0, y: y0, w: x1 - x0, h: y1 - y0 };
  return mode === 'free' ? clampFree(r, c, item) : r;
}

// Easy mode: line `index` after its end `corner` was dragged to `rect`. It stops where something is
// in its way; null when there is no room at all.
export function endedAt(c, index, rect, corner, round, item) {
  if (fitsEasy(c, index, rect, round, item)) return rect;
  const vertical = isVertical(item);
  const [at, size, side] = vertical ? ['y', 'h', c.h] : ['x', 'w', c.w];
  const from = rect[at];
  const to = from + rect[size];
  const first = corner === 'n' || corner === 'w';  // the end that moves
  const stops = gridLines(side).filter((v) => v > from && v < to);
  if (!first) stops.reverse();
  return stops.map((v) => (first ? { ...rect, [at]: v, [size]: to - v } : { ...rect, [size]: v - from }))
    .find((r) => fitsEasy(c, index, r, round, item)) || null;
}

// Default size of a new item, in pixels on the grid.
export function defaultRect(c, item) {
  const xs = gridLines(c.w);
  const ys = gridLines(c.h);
  if (isLine(item)) {
    const t = thicknessOf(item);
    return isVertical(item) ? { x: 0, y: 0, w: t, h: ys[LINE_CELLS] } : { x: 0, y: 0, w: xs[LINE_CELLS], h: t };
  }
  const dial = item.type === 'value' && hasDial(normalizeStyle(item.style));
  const [cw, ch] = DEFAULT_SIZE[dial ? 'gauge' : item.type === 'value' && item.big ? 'big' : sizeKind(item)];
  return { x: 0, y: 0, w: xs[cw] - xs[0], h: ys[ch] - ys[0] };
}

// Easy mode: the best place for a line of at most `length` near a point: one it passes through or
// lies close to, rather a bit shorter there than as long as asked somewhere else.
function lineSpot(c, length, round, item, near) {
  const vertical = isVertical(item);
  const [along, across] = vertical ? [near.y, near.x] : [near.x, near.y];
  const ends = gridLines(vertical ? c.h : c.w);
  let best = null;
  let bestCost = Infinity;
  for (const middle of lineStops(c, vertical)) {
    const beside = Math.abs(middle - across);
    if (beside >= bestCost) continue;
    for (const from of ends) {
      for (const to of ends) {
        const n = to - from;
        if (n < LINE_MIN_LENGTH || n > length + 2) continue;  // the grid lines are 18 to 20 apart
        const past = Math.max(0, from - along, along - to);
        const cost = Math.hypot(beside, past) + Math.max(0, length - n) / 4 + Math.abs((from + to) / 2 - along) / 8;
        if (cost >= bestCost) continue;
        const r = lineAt(from, n, middle, vertical, thicknessOf(item));
        if (!fitsEasy(c, -1, r, round, item)) continue;
        best = r;
        bestCost = cost;
      }
    }
  }
  return best;
}

// Easy mode: the first place on the grid (top to bottom, then left to right, nearest the
// middle first) where a rect of `size` fits; smaller sizes when it does not fit.
export function freeSpot(c, size, round, item, near) {
  if (isLine(item)) return lineSpot(c, Math.max(size.w, size.h), round, item, near || { x: c.w / 2, y: c.h / 2 });
  const xs = gridLines(c.w);
  const ys = gridLines(c.h);
  const min = minSize('easy', item);
  const cw = c.w / GRID;
  const ch = c.h / GRID;
  for (let scale = 1; scale >= 0.25; scale -= 0.25) {
    const w = Math.max(min.w, even(size.w * scale));
    const h = Math.max(min.h, even(size.h * scale));
    const spots = [];
    for (const y of ys) {
      for (const x of xs) {
        const r = { x, y, w, h };
        if (fitsEasy(c, -1, r, round, item)) spots.push(r);
      }
    }
    if (spots.length) {
      const target = near || { x: c.w / 2, y: c.h / 2 };
      const dist = (r) => Math.hypot(r.x + r.w / 2 - target.x, (r.y + r.h / 2 - target.y) * (cw / ch));
      spots.sort((a, b) => dist(a) - dist(b));
      return spots[0];
    }
    if (w === min.w && h === min.h) break;
  }
  return null;
}

// Easy mode: the place nearest to `rect` (same size, but a line may get shorter) where it fits,
// else null.
export function nearestFit(c, index, rect, round, item) {
  if (fitsEasy(c, index, rect, round, item)) return rect;
  const others = { ...c, items: c.items.filter((_, j) => j !== index) };
  const spot = freeSpot(others, rect, round, item, { x: rect.x + rect.w / 2, y: rect.y + rect.h / 2 });
  return spot && (isLine(item) || (spot.w === rect.w && spot.h === rect.h)) ? spot : null;
}

// A custom layout that looks like the page's current one: its preview (POST /api/preview)
// gives where each value is. The bar of the big value comes from the layout's settings.
export function fromPreview(preview, page, screen) {
  const c = emptyCustom(screen);
  const settings = (page && page.settings) || {};
  for (const [i, s] of ((preview && preview.slots) || []).entries()) {
    if (!s.rect || !s.key) continue;
    const big = s.kind === 'big';
    c.items.push(normalizeItem({
      type: 'value', key: s.key, ...s.rect, big, style: s.style, labelAlign: ((page && page.labelAligns) || [])[i],
      bar: big && (settings.bigBar === undefined ? true : !!settings.bigBar),
      barMin: settings.barMin ?? 0, barMax: settings.barMax ?? 7500,
    }));
  }
  if (preview && preview.status && preview.status.w) c.items.push(normalizeItem({ type: 'status', ...preview.status }));
  c.items = c.items.slice(0, MAX_ITEMS);
  return c;
}

// A layout with one gauge of `design` over the whole screen. `offered`: the keys of the values there are;
// it gets the ones that suit it. null without any.
export function fullScreenGauge(design, offered, screen) {
  const key = fitKey(design, offered);
  if (!key) return null;
  const c = emptyCustom(screen);
  c.items.push(normalizeItem({
    type: 'value', key, x: EDGE, y: EDGE, w: even(c.w - 2 * EDGE), h: even(c.h - 2 * EDGE), style: 'both', look: { design },
    parts: fitParts(design, key, [], offered),
  }));
  return c;
}

// Easy mode for a layout made in free mode: items that overlap, stick out or are too
// small get a new place where they fit (bottom ones first). `failed` lists the items that
// found no place; then nothing should change.
export function tidyForEasy(c, round) {
  const out = c.items.map(() => null);
  const placed = { ...c, mode: 'easy', items: [] };
  // First the items that are fine where they are (the bottom one wins an overlap) ...
  c.items.forEach((it, i) => {
    if (!fitsEasy(placed, -1, it, round, it)) return;
    placed.items.push(it);
    out[i] = it;
  });
  // ... then the others around them: in place at the smallest size, else the nearest free spot.
  const moved = [];
  const failed = [];
  c.items.forEach((it, i) => {
    if (out[i]) return;
    const min = minSize('easy', it);
    const sized = { ...it, w: Math.max(it.w, min.w), h: Math.max(it.h, min.h) };
    const spot = fitsEasy(placed, -1, sized, round, it)
      ? sized : freeSpot(placed, sized, round, it, { x: it.x + it.w / 2, y: it.y + it.h / 2 });
    if (!spot) {
      failed.push(i);
      out[i] = it;
      return;
    }
    const next = { ...it, x: spot.x, y: spot.y, w: spot.w, h: spot.h };
    placed.items.push(next);
    out[i] = next;
    moved.push(i);
  });
  return { custom: { ...c, mode: 'easy', items: out }, moved, failed };
}

export function raise(c, i) {
  if (i < 0 || i >= c.items.length - 1) return i;
  [c.items[i], c.items[i + 1]] = [c.items[i + 1], c.items[i]];
  return i + 1;
}

export function lower(c, i) {
  if (i <= 0 || i >= c.items.length) return i;
  [c.items[i], c.items[i - 1]] = [c.items[i - 1], c.items[i]];
  return i - 1;
}

export function hasStatus(c) {
  return c.items.some((it) => it.type === 'status');
}

export function hasClock(c) {
  return c.items.some((it) => it.type === 'clock');
}

export function hasGMeter(c) {
  return c.items.some((it) => it.type === 'gmeter');
}

// What a custom page shows, for the page list: "5 values, 2 lines, the CAN status and the clock".
export function itemSummary(c) {
  const values = c.items.filter((it) => it.type === 'value').flatMap(keysOf).length;
  const lines = c.items.filter(isLine).length;
  const parts = [`${values} value${values === 1 ? '' : 's'}`];
  if (lines) parts.push(`${lines} line${lines === 1 ? '' : 's'}`);
  for (const type of ['graph', 'map', ...ART_TYPES]) {
    const n = c.items.filter((it) => it.type === type).length;
    if (n) parts.push(`${n} ${type}${n === 1 ? '' : 's'}`);
  }
  if (hasGMeter(c)) parts.push('the G-meter');
  if (hasStatus(c)) parts.push('the CAN status');
  if (hasClock(c)) parts.push('the clock');
  return parts.length === 1 ? parts[0] : `${parts.slice(0, -1).join(', ')} and ${parts[parts.length - 1]}`;
}
