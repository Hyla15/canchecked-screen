// Custom page geometry (web/js/model/custom_layout.js): grid, visibility, moves and
// resizes in both modes, free spots, tidying up for easy mode.

import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  GRID, MAX_ITEMS, clampFree, defaultRect, emptyCustom, fitsEasy, freeSpot, fromPreview, gridLines,
  hasClock, hasProblems, itemSummary, lower, minSize, moved, nearestFit, normalizeCustom, overlaps, problems,
  raise, resized, tidyForEasy, visible,
} from '../../web/js/model/custom_layout.js';

const ROUND = { w: 466, h: 466, round: true };

// What the firmware's big1small4 and grid6 give on the round 466 screen (mock server).
const BIG1SMALL4 = {
  layout: 'big1small4',
  slots: [
    { kind: 'big', key: 'rpm', rect: { x: 78, y: 70, w: 310, h: 160 } },
    { kind: 'value', key: 'clt', rect: { x: 78, y: 240, w: 150, h: 74 } },
    { kind: 'value', key: 'afr', rect: { x: 238, y: 240, w: 150, h: 74 } },
    { kind: 'value', key: 'batt', rect: { x: 98, y: 322, w: 130, h: 70 } },
    { kind: 'value', key: '', rect: { x: 238, y: 322, w: 130, h: 70 } },
  ],
  status: { x: 108, y: 394, w: 250, h: 30 },
};

function withItems(items, mode = 'easy') {
  return { ...emptyCustom(ROUND), mode, items };
}

const value = (key, x, y, w, h) => ({ type: 'value', key, x, y, w, h, big: false, bar: false, barMin: 0, barMax: 7500 });

test('grid lines are even and span the screen', () => {
  const lines = gridLines(466);
  assert.equal(lines.length, GRID + 1);
  assert.equal(lines[0], 0);
  assert.equal(lines[GRID], 466);
  assert.ok(lines.every((l) => l % 2 === 0));
  assert.ok(lines.every((l, i) => i === 0 || l > lines[i - 1]));
});

test('visible: inside the circle of a round screen', () => {
  const c = emptyCustom(ROUND);
  assert.equal(visible({ x: 100, y: 100, w: 266, h: 266 }, c, true), true);
  assert.equal(visible({ x: 10, y: 10, w: 100, h: 60 }, c, true), false);   // a corner
  assert.equal(visible({ x: 10, y: 10, w: 100, h: 60 }, c, false), true);   // rectangular screen
  assert.equal(visible({ x: 0, y: 200, w: 60, h: 60 }, c, false), false);   // on the edge (pixel shift)
});

test('a page made from the current layout looks the same and is valid in easy mode', () => {
  const c = fromPreview(BIG1SMALL4, { settings: { bigBar: 1, barMax: 7000 } }, ROUND);
  assert.equal(c.mode, 'easy');
  assert.equal(c.items.length, 5);  // four values (the empty slot is left out) and the status
  assert.deepEqual(c.items[0], { type: 'value', key: 'rpm', x: 78, y: 70, w: 310, h: 160, big: true, bar: true, barMin: 0, barMax: 7000 });
  assert.equal(c.items[1].big, false);
  assert.equal(c.items[1].bar, false);
  assert.deepEqual(c.items[4], { type: 'status', x: 108, y: 394, w: 250, h: 30 });
  assert.equal(hasProblems(c, true), false);
  // Without the bar setting, the big value of big1small4 has its bar (the default).
  assert.equal(fromPreview(BIG1SMALL4, { settings: {} }, ROUND).items[0].bar, true);
  assert.equal(fromPreview(BIG1SMALL4, { settings: { bigBar: 0 } }, ROUND).items[0].bar, false);
});

test('moves: snapped in easy mode, even and on the screen in free mode', () => {
  const c = withItems([value('rpm', 100, 100, 120, 80)]);
  const lines = gridLines(466);
  const r = moved(c.items[0], 23, -7, c, 'easy', c.items[0]);
  assert.ok(lines.includes(r.x) && lines.includes(r.y));
  assert.equal(r.w, 120);
  const f = moved(c.items[0], 23, -7, c, 'free', c.items[0]);
  assert.deepEqual(f, { x: 124, y: 94, w: 120, h: 80 });
  const off = moved(c.items[0], 1000, 1000, c, 'free', c.items[0]);
  assert.deepEqual(off, { x: 346, y: 386, w: 120, h: 80 });  // stays on the screen
});

test('resizes keep the minimum size and snap the dragged edges', () => {
  const c = withItems([value('rpm', 100, 100, 120, 80)]);
  const it = c.items[0];
  const small = resized(it, 'se', -500, -500, c, 'easy', it);
  assert.deepEqual([small.x, small.y, small.w, small.h], [100, 100, 60, 40]);
  const big = resized(it, 'nw', -30, -30, c, 'easy', it);
  assert.ok(gridLines(466).includes(big.x));
  assert.equal(big.x + big.w, 220);  // the other corner stays
  const free = resized(it, 'ne', 13, -13, c, 'free', it);
  assert.deepEqual(free, { x: 100, y: 88, w: 134, h: 92 });
});

test('easy mode: no overlap, on the screen, minimum size', () => {
  const c = withItems([value('rpm', 100, 100, 120, 80), value('clt', 240, 100, 120, 80)]);
  assert.equal(fitsEasy(c, 0, { x: 100, y: 100, w: 120, h: 80 }, true), true);
  assert.equal(fitsEasy(c, 0, { x: 200, y: 100, w: 120, h: 80 }, true), false);  // over clt
  assert.equal(fitsEasy(c, 0, { x: 220, y: 200, w: 120, h: 80 }, true), true);
  assert.equal(fitsEasy(c, 0, { x: 100, y: 100, w: 40, h: 80 }, true), false);   // too narrow
  assert.equal(overlaps({ x: 0, y: 0, w: 10, h: 10 }, { x: 10, y: 0, w: 10, h: 10 }), false);  // touching
});

test('free spots for new items, and none when the screen is full', () => {
  const c = withItems([value('rpm', 78, 70, 310, 160)]);
  const size = defaultRect(c, { type: 'value' });
  const spot = freeSpot(c, size, true, { type: 'value' });
  assert.ok(spot);
  assert.equal(fitsEasy(c, -1, spot, true, { type: 'value' }), true);

  // Fill the screen with new items until nothing fits.
  const full = withItems([]);
  let n = 0;
  for (;;) {
    const s = freeSpot(full, size, true, { type: 'value' });
    if (!s) break;
    full.items.push(value(`v${n++}`, s.x, s.y, s.w, s.h));
    assert.ok(n < 200);
  }
  assert.ok(n >= 6);
  assert.equal(hasProblems(full, true), false);

  // Dropped on top of another item: the nearest place of the same size.
  const near = nearestFit(c, -1, { x: 150, y: 120, w: size.w, h: size.h }, true, { type: 'value' });
  assert.ok(near && !overlaps(near, c.items[0]));
});

test('tidy up: overlapping items get a free place; too many fail', () => {
  const c = withItems([value('rpm', 100, 100, 200, 120), value('clt', 150, 150, 120, 80), value('batt', 0, 0, 120, 80)], 'free');
  const p = problems(c, true);
  assert.deepEqual(p[0].overlap, [1]);
  assert.equal(p[2].hidden, true);
  const t = tidyForEasy(c, true);
  assert.deepEqual(t.failed, []);
  assert.deepEqual(t.moved, [1, 2]);
  assert.equal(hasProblems(t.custom, true), false);
  assert.deepEqual(t.custom.items[0], c.items[0]);  // the bottom one stays

  // Only the item dragged over another moves, not the ones around its new place.
  const page = fromPreview(BIG1SMALL4, { settings: {} }, ROUND);
  page.mode = 'free';
  Object.assign(page.items[1], { x: 134, y: 114 });  // CLT onto RPM
  const t1 = tidyForEasy(page, true);
  assert.deepEqual(t1.moved, [1]);
  assert.equal(hasProblems(t1.custom, true), false);
  assert.deepEqual(t1.custom.items.filter((_, i) => i !== 1), page.items.filter((_, i) => i !== 1));

  // Items shrink to fit when needed ...
  const crowded = withItems(Array.from({ length: 12 }, (_, i) => value(`v${i}`, 120, 120, 220, 200)), 'free');
  const t2 = tidyForEasy(crowded, true);
  assert.deepEqual(t2.failed, []);
  assert.equal(hasProblems(t2.custom, true), false);
  // ... but a small screen runs out of room.
  const tiny = { mode: 'free', w: 130, h: 130, items: Array.from({ length: 8 }, (_, i) => value(`v${i}`, 10, 10, 100, 80)) };
  assert.ok(tidyForEasy(tiny, false).failed.length > 0);
});

test('free mode: clamped to the screen, even, minimum size', () => {
  const c = emptyCustom(ROUND);
  assert.deepEqual(clampFree({ x: -11, y: 461, w: 9, h: 501 }, c, { type: 'value' }), { x: 0, y: 0, w: 32, h: 466 });
  assert.deepEqual(clampFree({ x: 13, y: 15, w: 101, h: 51 }, c, { type: 'status' }), { x: 14, y: 16, w: 102, h: 52 });
});

test('normalized as the firmware stores it', () => {
  const items = [
    { type: 'gauge', x: 0, y: 0, w: 40, h: 40 },
    { type: 'value', x: 0, y: 0, w: 40, h: 40 },
    { key: 'rpm', x: 0, y: 0, w: 10, h: 40 },
    { type: 'status', x: 1.4, y: 2, w: 40, h: 20 },
    { type: 'status', x: 0, y: 0, w: 40, h: 20 },
    ...Array.from({ length: 14 }, () => ({ key: 'rpm', x: 0, y: 0, w: 40, h: 40, big: 1 })),
  ];
  const c = normalizeCustom({ mode: 'weird', w: -3, items }, ROUND);
  assert.equal(c.mode, 'easy');
  assert.equal(c.w, 466);
  assert.equal(c.items.length, MAX_ITEMS);
  assert.deepEqual(c.items[0], { type: 'status', x: 1, y: 2, w: 40, h: 20 });
  assert.deepEqual(c.items[1], { type: 'value', key: 'rpm', x: 0, y: 0, w: 40, h: 40, big: true, bar: false, barMin: 0, barMax: 7500 });
});

test('drawing order: forward and backward', () => {
  const c = withItems([value('a', 0, 0, 40, 40), value('b', 0, 0, 40, 40), value('c', 0, 0, 40, 40)], 'free');
  assert.equal(raise(c, 0), 1);
  assert.deepEqual(c.items.map((i) => i.key), ['b', 'a', 'c']);
  assert.equal(raise(c, 2), 2);  // already on top
  assert.equal(lower(c, 1), 0);
  assert.deepEqual(c.items.map((i) => i.key), ['a', 'b', 'c']);
});

test('the clock: one per page, its options kept, sized like the firmware expects', () => {
  const c = normalizeCustom({
    items: [
      { type: 'clock', x: 150, y: 20, w: 166, h: 56, seconds: 1, hour12: false, key: 'rpm', big: true },
      { type: 'clock', x: 0, y: 0, w: 100, h: 40 },
      { type: 'value', key: 'rpm', x: 100, y: 100, w: 200, h: 120 },
    ],
  }, ROUND);
  assert.equal(c.items.length, 2);  // the second clock is dropped, as by the firmware
  assert.deepEqual(c.items[0], { type: 'clock', x: 150, y: 20, w: 166, h: 56, seconds: true, hour12: false });
  assert.equal(hasClock(c), true);
  assert.equal(itemSummary(c), '1 value and the clock');
  assert.equal(itemSummary({ items: [...c.items, { type: 'status' }] }), '1 value, the CAN status and the clock');

  const size = defaultRect(c, { type: 'clock' });
  assert.ok(size.w > size.h * 2);  // a line of digits
  assert.deepEqual(minSize('easy', { type: 'clock' }), { w: 60, h: 24 });
  const spot = freeSpot(c, size, true, { type: 'clock' });
  assert.ok(spot && fitsEasy(c, -1, spot, true, { type: 'clock' }));
});
