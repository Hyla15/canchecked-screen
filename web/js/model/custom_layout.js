// A page laid out by hand (layout "custom"): where each value, the CAN status line and the
// clock go, in screen pixels. Plain data and pure functions; the editor is pages/layout_editor.js.
//
// Two modes:
//  - easy: moves and sizes snap to a grid, items never overlap and stay inside the
//    visible area (inside the circle on a round screen);
//  - free: any position and size, items may overlap (later items are drawn on top).
// The firmware draws what is stored either way (lib/dashcore custom_layout.h).

import { hasDial, normalizeStyle } from './gauge.js';
import { storedLook } from './gauge_design.js';

export const CUSTOM_ID = 'custom';
export const MAX_ITEMS = 12;          // as the firmware (kMaxCustomItems)
export const GRID = 24;               // easy mode: grid lines per side
export const EDGE = 2;                // kept free at the screen edge (pixel shift)
export const MIN_SIZE = {
  easy: { value: { w: 60, h: 40 }, status: { w: 60, h: 18 }, clock: { w: 60, h: 24 } },
  free: { value: { w: 32, h: 24 }, status: { w: 32, h: 16 }, clock: { w: 32, h: 16 } },
};
export const DEFAULT_SIZE = { value: [8, 4], big: [14, 7], gauge: [9, 9], status: [10, 2], clock: [8, 3] };  // in grid cells

// Items of which a page has at most one (as the firmware).
const SINGLE = new Set(['status', 'clock']);
const sizeKind = (item) => (item.type === 'status' || item.type === 'clock' ? item.type : 'value');

const even = (v) => Math.round(v / 2) * 2;

export function emptyCustom(screen) {
  return { mode: 'easy', w: screen.w, h: screen.h, items: [] };
}

// An item as the firmware writes it, so a saved page compares equal to the draft.
export function normalizeItem(it) {
  const rect = { x: Math.round(Number(it.x) || 0), y: Math.round(Number(it.y) || 0), w: Math.round(Number(it.w) || 0), h: Math.round(Number(it.h) || 0) };
  if (it.type === 'status') return { type: 'status', ...rect };
  if (it.type === 'clock') return { type: 'clock', ...rect, seconds: !!it.seconds, hour12: !!it.hour12 };
  const barMin = Number(it.barMin);
  const barMax = Number(it.barMax);
  const style = normalizeStyle(it.style);
  // A gauge's own look (design, colours); none: the default look of the Display tab.
  const look = it.look && typeof it.look === 'object' ? storedLook(it.look) || { design: 'classic' } : null;
  return {
    type: 'value', key: String(it.key || ''), ...rect, ...(style === 'number' ? {} : { style }), ...(look ? { look } : {}),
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
    if (out.items.length >= MAX_ITEMS) break;
    if (!SINGLE.has(it.type) && it.type !== 'value' && it.type !== undefined) continue;
    const n = normalizeItem(it);
    if (n.w < 16 || n.h < 16) continue;
    if (n.type === 'value' && !n.key) continue;
    if (SINGLE.has(n.type) && seen.has(n.type)) continue;
    seen.add(n.type);
    out.items.push(n);
  }
  return out;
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

// Fully visible: inside the screen with EDGE to spare, and inside the circle when round.
export function visible(r, c, round) {
  if (r.x < EDGE || r.y < EDGE || r.x + r.w > c.w - EDGE || r.y + r.h > c.h - EDGE) return false;
  if (!round) return true;
  const cx = c.w / 2;
  const cy = c.h / 2;
  const rad = Math.min(c.w, c.h) / 2 - EDGE;
  for (const x of [r.x, r.x + r.w]) {
    for (const y of [r.y, r.y + r.h]) {
      if ((x - cx) ** 2 + (y - cy) ** 2 > rad * rad) return false;
    }
  }
  return true;
}

export function minSize(mode, item) {
  return MIN_SIZE[mode === 'free' ? 'free' : 'easy'][sizeKind(item)];
}

// Whether `rect` is a valid place for item `index` (-1: a new item) in easy mode.
export function fitsEasy(c, index, rect, round, item) {
  const min = minSize('easy', item || c.items[index] || {});
  if (rect.w < min.w || rect.h < min.h) return false;
  if (!visible(rect, c, round)) return false;
  return c.items.every((other, j) => j === index || !overlaps(rect, other));
}

// What is wrong per item: overlapping items, not fully visible, smaller than easy mode allows.
export function problems(c, round) {
  return c.items.map((it, i) => ({
    overlap: c.items.map((o, j) => (j !== i && overlaps(it, o) ? j : -1)).filter((j) => j >= 0),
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

// The rect after dragging by (dx, dy) in canvas pixels.
export function moved(start, dx, dy, c, mode, item) {
  if (mode === 'free') return clampFree({ ...start, x: start.x + dx, y: start.y + dy }, c, item);
  const xs = gridLines(c.w);
  const ys = gridLines(c.h);
  return { x: snap(start.x + dx, xs), y: snap(start.y + dy, ys), w: start.w, h: start.h };
}

// The rect after dragging corner `corner` ('nw', 'ne', 'sw', 'se') by (dx, dy).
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

// Default size of a new item, in pixels on the grid.
export function defaultRect(c, item) {
  const dial = item.type === 'value' && hasDial(normalizeStyle(item.style));
  const [cw, ch] = DEFAULT_SIZE[dial ? 'gauge' : item.type === 'value' && item.big ? 'big' : sizeKind(item)];
  const xs = gridLines(c.w);
  const ys = gridLines(c.h);
  return { x: 0, y: 0, w: xs[cw] - xs[0], h: ys[ch] - ys[0] };
}

// Easy mode: the first place on the grid (top to bottom, then left to right, nearest the
// middle first) where a rect of `size` fits; smaller sizes when it does not fit.
export function freeSpot(c, size, round, item, near) {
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

// Easy mode: the place nearest to `rect` (same size) where it fits, else null.
export function nearestFit(c, index, rect, round, item) {
  if (fitsEasy(c, index, rect, round, item)) return rect;
  const others = { ...c, items: c.items.filter((_, j) => j !== index) };
  const spot = freeSpot(others, rect, round, item, { x: rect.x + rect.w / 2, y: rect.y + rect.h / 2 });
  return spot && spot.w === rect.w && spot.h === rect.h ? spot : null;
}

// A custom layout that looks like the page's current one: its preview (POST /api/preview)
// gives where each value is. The bar of the big value comes from the layout's settings.
export function fromPreview(preview, page, screen) {
  const c = emptyCustom(screen);
  const settings = (page && page.settings) || {};
  for (const s of (preview && preview.slots) || []) {
    if (!s.rect || !s.key) continue;
    const big = s.kind === 'big';
    c.items.push(normalizeItem({
      type: 'value', key: s.key, ...s.rect, big, style: s.style,
      bar: big && (settings.bigBar === undefined ? true : !!settings.bigBar),
      barMin: settings.barMin ?? 0, barMax: settings.barMax ?? 7500,
    }));
  }
  if (preview && preview.status && preview.status.w) c.items.push(normalizeItem({ type: 'status', ...preview.status }));
  c.items = c.items.slice(0, MAX_ITEMS);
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

// What a custom page shows, for the page list: "5 values, the CAN status and the clock".
export function itemSummary(c) {
  const values = c.items.filter((it) => it.type === 'value').length;
  const parts = [`${values} value${values === 1 ? '' : 's'}`];
  if (hasStatus(c)) parts.push('the CAN status');
  if (hasClock(c)) parts.push('the clock');
  return parts.length === 1 ? parts[0] : `${parts.slice(0, -1).join(', ')} and ${parts[parts.length - 1]}`;
}
