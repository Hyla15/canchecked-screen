// Custom page geometry (web/js/model/custom_layout.js): grid, visibility, moves and
// resizes in both modes, free spots, tidying up for easy mode.

import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  GRID, MAX_ITEMS, MAX_OF, clampFree, defaultRect, emptyCustom, endedAt, fitsEasy, freeSpot, fromPreview, gridLines,
  handlesOf, hasClock, hasProblems, inTheWay, isFull, isVertical, itemSummary, lower, minSize, moved, nearestFit, newLine,
  fullScreenGauge, normalizeCustom, normalizeItem, overlaps, problems, raise, resized, thicknessOf, tidyForEasy, visible, withThickness,
} from '../../web/js/model/custom_layout.js';
import { DESIGN_IDS, designValues } from '../../web/js/model/gauge.js';
import { keysOf } from '../../web/js/model/gauge_values.js';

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

test('a round dial has nothing in its corners: it may fill the round screen', () => {
  const screen = { w: 466, h: 466 };
  const keys = ['rpm', 'clt', 'afr', 'tps', 'oil_press', 'oil_temp'];
  for (const design of DESIGN_IDS) {
    const c = fullScreenGauge(design, keys, screen);
    const [item] = c.items;
    assert.deepEqual([c.items.length, item.x, item.y, item.w, item.h, item.look.design], [1, 2, 2, 462, 462, design]);
    assert.deepEqual(problems(c, true), [{ overlap: [], hidden: false, small: false }], design);
    assert.equal(keysOf(item).length, designValues(design), design);
    assert.equal(visible({ ...item, x: 40 }, c, true), false, 'beside the screen');
    assert.equal(visible({ ...item, w: 200, h: 200, x: 20, y: 20 }, c, true), false, 'in a corner');
    assert.equal(visible({ ...item, w: 300, h: 300, x: 83, y: 83 }, c, true), true);
  }
  const wide = { type: 'value', x: 10, y: 100, w: 446, h: 220, style: 'both', look: { design: 'ring' } };
  assert.equal(visible(wide, screen, true), false, 'a half circle has corners');
  assert.equal(visible({ type: 'value', x: 2, y: 2, w: 462, h: 462 }, screen, true), false, 'and so has a number');
  assert.equal(fullScreenGauge('ring', [], screen), null);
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

test('where the label of a number goes: kept when it is not the middle, and copied with a layout', () => {
  const stored = (labelAlign) => normalizeItem({ ...value('rpm', 0, 0, 60, 60), labelAlign });
  assert.equal(stored('left').labelAlign, 'left');
  assert.equal(stored('right').labelAlign, 'right');
  for (const align of ['center', undefined, 'top', 3]) assert.ok(!('labelAlign' in stored(align)), `${align}`);
  const c = fromPreview(BIG1SMALL4, { labelAligns: ['center', 'left', 'right'] }, ROUND);
  assert.deepEqual(c.items.map((it) => it.labelAlign), [undefined, 'left', 'right', undefined, undefined]);
});

// ---- dividing lines ----------------------------------------------------------------------------------

const line = (x, y, w, h, color = '#808080') => ({ type: 'line', x, y, w, h, color });

test('a line as the firmware stores it: an even thickness from 2 to 20 along its longer side', () => {
  assert.deepEqual(normalizeItem({ type: 'line', x: 10.4, y: 20, w: 200, h: 5, color: '#ff8c00', key: 'rpm' }), line(10, 20, 200, 6, '#FF8C00'));
  assert.deepEqual(normalizeItem({ type: 'line', x: 0, y: 0, w: 1, h: 100, color: 'red' }), line(0, 0, 2, 100));
  assert.deepEqual(normalizeItem(line(0, 0, 40, 300)), line(0, 0, 20, 300));
  assert.equal(isVertical(line(0, 0, 4, 100)), true);
  assert.equal(isVertical(line(0, 0, 100, 4)), false);
  assert.equal(thicknessOf(line(0, 0, 100, 4)), 4);
});

test('lines are counted apart from the other items, and too short ones are left out', () => {
  const lines = Array.from({ length: MAX_OF.line + 2 }, (_, i) => line(0, i * 20, 100, 4));
  const values = Array.from({ length: MAX_ITEMS + 2 }, () => value('rpm', 0, 0, 40, 40));
  const c = normalizeCustom({ items: [line(0, 0, 12, 4), ...lines, ...values] }, ROUND);
  assert.equal(c.items.filter((it) => it.type === 'line').length, MAX_OF.line);
  assert.equal(c.items.filter((it) => it.type === 'value').length, MAX_ITEMS);
  assert.equal(isFull(c, { type: 'line' }), true);
  assert.equal(isFull(c, { type: 'clock' }), true);
  c.items.shift();
  assert.equal(isFull(c, { type: 'line' }), false);
  assert.equal(isFull(c, { type: 'value' }), true);
  assert.equal(itemSummary({ items: [value('a', 0, 0, 9, 9), line(0, 0, 90, 4)] }), '1 value and 1 line');
  assert.equal(itemSummary({ items: [line(0, 0, 90, 4), line(0, 0, 90, 4), { type: 'clock' }] }), '0 values, 2 lines and the clock');
});

test('a new line is half the screen long, and as the last one on the page', () => {
  const empty = withItems([]);
  assert.deepEqual(newLine(empty, false).color, '#808080');
  for (const vertical of [false, true]) {
    const item = newLine(withItems([line(100, 100, 100, 8, '#FF0000')]), vertical);
    const size = defaultRect(empty, item);
    assert.deepEqual([size.w, size.h], vertical ? [8, 234] : [234, 8]);
    assert.equal(item.color, '#FF0000');
  }
  assert.equal(thicknessOf(newLine(empty, true)), 4);
  const spot = freeSpot(empty, defaultRect(empty, newLine(empty, false)), true, newLine(empty, false));
  assert.ok(Math.abs(spot.x + spot.w / 2 - 233) <= 20 && Math.abs(spot.y + 2 - 233) <= 10, 'in the middle');
});

test('easy mode: a line lies on the grid with its middle, between items that touch', () => {
  const xs = gridLines(466);
  const c = withItems([value('a', xs[4], xs[8], xs[12] - xs[4], xs[4]), value('b', xs[12], xs[8], xs[20] - xs[12], xs[4])]);
  const start = { x: 100, y: 200, w: 4, h: 78 };
  const item = line(100, 200, 4, 78);
  const r = moved(start, xs[12] - 100 + 5, xs[8] - 200 - 3, c, 'easy', item);
  assert.equal(r.x + 2, xs[12], 'its middle on the edge of both');
  assert.equal(r.y, xs[8]);
  assert.equal(fitsEasy(c, -1, r, true, item), true);
  assert.equal(fitsEasy(c, -1, { ...r, x: xs[14] }, true, item), false, 'not through an item');
  // The same place for every thickness: the middle at most one pixel off.
  for (let t = 2; t <= 20; t += 2) {
    const thick = withThickness({ ...item, ...r }, t, c);
    assert.equal(thicknessOf(thick), t);
    assert.ok(Math.abs(thick.x + t / 2 - xs[12]) <= 1, `${t}: ${thick.x}`);
    assert.equal(thick.x % 2, 0);
    assert.equal(fitsEasy(c, -1, thick, true, item), true);
    assert.deepEqual(withThickness(thick, 4, c), { ...item, ...r }, 'and back where it was');
  }
});

test('easy mode: a line goes halfway between two items, also when they are not on the grid', () => {
  const c = fromPreview(BIG1SMALL4, {}, ROUND);  // rows with 8 to 10 pixels between them
  const item = line(116, 100, 234, 4);
  for (const [finger, middle] of [[233, 235], [312, 318], [322, 318]]) {
    const r = moved(item, 0, finger - 102, c, 'easy', item);
    assert.ok(Math.abs(r.y + 2 - middle) <= 1, `${finger}: ${r.y}`);
    assert.equal(r.y % 2, 0);
    assert.equal(fitsEasy(c, -1, r, true, item), true);
  }
});

test('easy mode: a line that does not fit gets shorter rather than going somewhere else', () => {
  const c = fromPreview(BIG1SMALL4, {}, ROUND);
  // Between CLT and AFR, below RPM and above the CAN status: tapped, dropped and dragged there.
  const item = newLine(c, true);
  const spot = freeSpot(c, defaultRect(c, item), true, item);
  assert.deepEqual(spot, { x: 230, y: 234, w: 4, h: 154 });
  assert.deepEqual(nearestFit(c, -1, { x: 230, y: 214, w: 4, h: 234 }, true, item), { x: 230, y: 234, w: 4, h: 154 });
  // As long as asked where that fits, around the place asked for.
  const flat = newLine(c, false);
  const across = freeSpot(c, defaultRect(c, flat), true, flat);
  assert.deepEqual([across.x, across.w], [116, 234]);
  // The next ones take other places, until there are none.
  const all = { ...c, items: c.items.slice() };
  for (let i = 0; i < 6; i++) {
    const r = freeSpot(all, defaultRect(all, flat), true, flat);
    assert.ok(r && fitsEasy(all, -1, r, true, flat), `line ${i + 1}`);
    all.items.push({ ...flat, ...r });
  }
  assert.equal(hasProblems(all, true), false);
  const full = withItems([value('a', 0, 0, 466, 466)]);
  assert.equal(freeSpot(full, defaultRect(full, flat), true, flat), null);
  assert.equal(nearestFit(full, -1, line(100, 230, 200, 4), true, flat), null);
});

test('easy mode: an end of a line stops at an item', () => {
  const c = fromPreview(BIG1SMALL4, {}, ROUND);
  c.items.push(line(232, 272, 4, 58));
  const i = c.items.length - 1;
  const drag = (end, dy) => endedAt(c, i, resized(c.items[i], end, 0, dy, c, 'easy', c.items[i]), end, true, c.items[i]);
  assert.deepEqual(drag('s', 400), { x: 232, y: 272, w: 4, h: 116 }, 'at the CAN status');
  assert.deepEqual(drag('n', -200), { x: 232, y: 234, w: 4, h: 96 }, 'at RPM');
  assert.deepEqual(drag('s', 20), { x: 232, y: 272, w: 4, h: 78 }, 'and free before that');
  const inside = withItems([value('a', 78, 78, 310, 310), line(100, 230, 200, 4)]);
  assert.equal(endedAt(inside, 1, line(100, 230, 250, 4), 'e', true, inside.items[1]), null);
});

test('lines may cross, but not lie on each other', () => {
  assert.equal(inTheWay(line(0, 100, 200, 4), line(100, 0, 4, 200)), false);
  assert.equal(inTheWay(line(0, 100, 200, 4), line(50, 100, 200, 2)), true);
  assert.equal(inTheWay(line(50, 100, 200, 2), line(0, 100, 200, 4)), true, 'the same the other way round');
  assert.equal(inTheWay(line(0, 100, 200, 4), line(200, 100, 200, 4)), false, 'end to end');
  const [a, b] = gridLines(466).slice(10, 12);
  assert.equal(inTheWay(line(0, a - 10, 200, 20), line(0, b - 10, 200, 20)), false, 'the thickest on two grid lines');
  const through = value('a', 50, 50, 100, 100);
  assert.equal(inTheWay(line(0, 100, 200, 4), through), true);
  assert.equal(inTheWay(through, line(0, 100, 200, 4)), true);
  assert.equal(inTheWay(through, line(0, 40, 200, 20)), false, 'along its edge');
});

test('a line may stick out of the round screen, which cuts it off, but not be beside it', () => {
  const c = emptyCustom(ROUND);
  assert.equal(visible(line(0, 60, 466, 4), c, true), true);
  assert.equal(visible(line(0, 0, 100, 4), c, true), false, 'in a corner');
  assert.equal(visible(line(0, 0, 100, 4), c, false), true);
  assert.equal(visible(line(400, 60, 100, 4), c, true), false, 'outside the square');
});

test('a line is made longer at its ends, and keeps its thickness and direction', () => {
  assert.deepEqual(handlesOf(line(0, 0, 100, 4)), ['w', 'e']);
  assert.deepEqual(handlesOf(line(0, 0, 4, 100)), ['n', 's']);
  assert.deepEqual(handlesOf(value('a', 0, 0, 100, 100)), ['nw', 'ne', 'sw', 'se']);
  const c = emptyCustom(ROUND);
  const item = line(116, 230, 234, 6);
  for (const mode of ['easy', 'free']) {
    const longer = resized(item, 'e', 60, 90, c, mode, item);
    assert.ok(longer.w > 234 && longer.x === 116, mode);
    assert.deepEqual([longer.y, longer.h], [230, 6]);
    const short = resized(item, 'w', 900, 0, c, mode, item);
    assert.equal(short.w, 24, 'never so short that it turns');
    assert.equal(short.x + short.w, 350);
  }
  assert.deepEqual(clampFree({ x: -50, y: 464, w: 900, h: 6 }, c, item), { x: 0, y: 460, w: 466, h: 6 });
});

test('tidy up: a line through a value moves, the value stays', () => {
  const c = withItems([value('a', 116, 116, 234, 116), line(100, 170, 200, 4)], 'free');
  assert.deepEqual(problems(c, true).map((p) => p.overlap), [[1], [0]]);
  const t = tidyForEasy(c, true);
  assert.deepEqual(t.failed, []);
  assert.deepEqual(t.moved, [1]);
  assert.equal(hasProblems(t.custom, true), false);
  assert.equal(thicknessOf(t.custom.items[1]), 4);
});
