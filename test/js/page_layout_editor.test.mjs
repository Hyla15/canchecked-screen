// The editor of a page of "Your own" (web/js/pages/layout_editor.js, with the looks of
// look_editor.js): dragging with a finger, adding, and the panel of the selected item. The
// screen is 466 x 466 and drawn as large, so a finger's place is a place on the screen.

import assert from 'node:assert/strict';
import { afterEach, beforeEach, test } from 'node:test';

import { byText, control, enter, hasText, installBrowser, press, until, wait } from './fake_browser.mjs';
import { NEW_MAP } from '../../web/js/model/correction_map.js';
import { createLayoutEditor } from '../../web/js/pages/layout_editor.js';

const SCREEN = { w: 466, h: 466, round: true };
const LABELS = {
  rpm: { label: 'RPM', unit: '', decimals: 0, available: true },
  clt: { label: 'CLT', unit: '°C', decimals: 0, available: true },
  afr: { label: 'AFR', unit: '', decimals: 1, available: true },
  '5:X': { label: 'X', unit: 'V', decimals: 2, available: false },
  oil_press: { label: 'Oil P', unit: 'kPa', decimals: 0, available: true, off: true },
};

let browser;
let editor;
let custom;
let toasts;
let changes;
let defaultLook;
let backdrops;
let shift;
let time;
let peaks;
let mapsChanged;
let wholeMap;
let fahrenheit;

beforeEach(() => {
  browser = installBrowser({ page: true, speed: 10 });
  toasts = [];
  changes = 0;
  defaultLook = { design: 'classic' };
  backdrops = [];
  shift = [];
  peaks = [];
  mapsChanged = 0;
  wholeMap = 0;
  fahrenheit = false;
  time = async () => ({ valid: false, rtc: false });
  editor = createLayoutEditor({
    screen: SCREEN,
    toast: (text) => toasts.push(text),
    onChange: () => { changes++; },
    describe: (key) => LABELS[key] || { label: key, unit: '', decimals: 1, available: true },
    unitOf: (key) => (fahrenheit && key === 'clt' ? { text: '°F', scale: 5 / 9, offset: -160 / 9 } : null),
    values: () => ['rpm', 'clt', 'afr'].map((key) => ({ key, label: LABELS[key].label })),
    gauge: (key, look) => ({ scale: { min: 0, max: 100 }, zones: [], theme: { needle: '#FF4A1C' }, look: look || defaultLook }),
    clockStatus: () => time(),
    shiftLights: () => shift,
    backdrop: (occupied) => { backdrops.push(occupied); return null; },
    defaultLook: () => defaultLook,
    setDefaultLook: (look) => { defaultLook = look; },
    looks: { get: () => defaultLook, set: (look) => { defaultLook = look; } },
    wantPeak: (key) => peaks.push(key),
    maps: {
      start: () => ({ type: 'map', ...structuredClone(NEW_MAP) }), changed: () => { mapsChanged++; }, notes: () => [{ text: 'Nothing is collected: x.', bad: true }],
      choices: () => ['rpm', 'tps', 'clt', 'afr', 'afr_target', '5:X'].map((key) => ({ key, label: key })), ownUnit: () => '', whole: () => { wholeMap++; },
    },
    helpValues: (key) => (key === 'afr' ? [{ key: 'clt', label: 'CLT' }] : []),
  });
  document.getElementById('view').append(editor.el);
  edit([
    { type: 'value', key: 'rpm', x: 116, y: 78, w: 232, h: 116, big: true, bar: false },
    { type: 'value', key: 'clt', x: 98, y: 232, w: 116, h: 78, big: false, bar: false },
    { type: 'status', x: 136, y: 388, w: 194, h: 38 },
  ]);
});
afterEach(() => browser.uninstall());

function edit(items, mode = 'easy') {
  custom = { mode, w: 466, h: 466, items };
  editor.setCustom(custom, true);
}
const svgEl = () => editor.el.querySelector('.editor');
const itemEl = (i) => svgEl().querySelectorAll('.item').find((g) => g.dataset.item === String(i));
const corner = (c) => svgEl().querySelectorAll('.handle').find((g) => g.dataset.corner === c);
const at = (x, y, extra) => ({ clientX: x, clientY: y, pointerId: 1, ...extra });
const rect = (i) => { const { x, y, w, h } = custom.items[i]; return [x, y, w, h]; };
const help = () => editor.el.children[1].textContent;
const panel = () => editor.el.lastChild;
const chip = (text) => byText(editor.el, 'button', `+ ${text}`);

function drag(el, from, to, { drop = true } = {}) {
  el.fire('pointerdown', at(...from));
  svgEl().fire('pointermove', at(...to));
  if (drop) svgEl().fire('pointerup', at(...to));
}
const tap = (i) => drag(itemEl(i), [0, 0], [1, 1]);

// ---- dragging ------------------------------------------------------------------------------------

test('drag an item: it snaps to the grid, and Undo brings it back', async () => {
  const before = rect(1);
  drag(itemEl(1), [150, 270], [150 + 120, 270 + 1], { drop: false });
  assert.equal(editor.dragging(), true);
  let idle = false;
  editor.whenIdle(() => { idle = true; });
  await until(() => svgEl().querySelector('.dragging') && svgEl().querySelector('.grid'));
  svgEl().fire('pointermove', at(0, 0, { pointerId: 2 }));  // another finger: nothing
  svgEl().fire('pointerup', at(0, 0, { pointerId: 2 }));
  assert.equal(idle, false, 'a redraw waits for the finger');
  svgEl().fire('pointerup', at(270, 271));
  assert.equal(idle, true);
  assert.notDeepEqual(rect(1), before);
  assert.equal(rect(1)[0] % 2, 0);
  assert.equal(changes, 1);
  press(editor.el, 'Undo');
  assert.deepEqual(rect(1), before);
  assert.equal(byText(editor.el, 'button', 'Undo').disabled, true);
  editor.whenIdle(() => { idle = 'at once'; });
  assert.equal(idle, 'at once');
});

test('a tap selects; a tap beside the items lets go', () => {
  assert.ok(hasText(panel(), 'p', 'Tap an item on the screen to change it.'));
  tap(0);
  assert.equal(changes, 0);
  assert.ok(hasText(panel(), 'h3', 'RPM'));
  assert.equal(svgEl().querySelectorAll('.handle').length, 4);
  svgEl().fire('pointerdown', at(5, 5));
  assert.equal(svgEl().querySelectorAll('.handle').length, 0);
  svgEl().fire('pointerdown', at(5, 5));
  itemEl(0).fire('pointerdown', at(0, 0, { button: 2 }));
  assert.equal(editor.dragging(), false, 'the right button does nothing');
});

test('drag a corner to resize', () => {
  tap(1);
  drag(corner('se'), [214, 310], [214 + 40, 310]);
  assert.ok(rect(1)[2] > 116);
  assert.equal(rect(1)[3], 78);
});

test('in Easy mode nothing lands on another item or off the round screen', () => {
  const before = rect(1);
  drag(itemEl(1), [150, 270], [150 + 60, 270 - 150]);  // onto RPM: goes to the nearest free place
  const [x, y, w, h] = rect(1);
  assert.deepEqual([w, h], before.slice(2));
  assert.ok(x + w <= 116 || x >= 348 || y + h <= 78 || y >= 194, `${x}, ${y} is not on RPM`);

  edit([{ type: 'value', key: 'rpm', x: 78, y: 78, w: 310, h: 310, big: true, bar: false }, { type: 'value', key: 'clt', x: 0, y: 0, w: 310, h: 310 }]);
  drag(itemEl(1), [10, 10], [60, 60]);
  assert.deepEqual(toasts, ['No room there: items cannot overlap or stick out in Easy mode.']);
  assert.deepEqual(rect(1), [0, 0, 310, 310]);
});

test('drag an item off the screen to remove it; a broken-off drag changes nothing', async () => {
  drag(itemEl(1), [150, 270], [150, 500], { drop: false });
  const note = byText(editor.el, 'div', 'Release to remove');
  await until(() => !note.hidden);
  svgEl().fire('pointercancel', at(150, 500));
  assert.equal(custom.items.length, 3);
  assert.equal(note.hidden, true);
  drag(itemEl(1), [150, 270], [150, 500]);
  assert.equal(custom.items.length, 2);
  assert.deepEqual(toasts, ['CLT removed. Undo brings it back.']);
  press(editor.el, 'Undo');
  assert.equal(custom.items.length, 3);
});

// ---- adding --------------------------------------------------------------------------------------

const question = () => until(() => document.body.querySelector('.overlay'), 'the question');
const choice = (root, id) => root.querySelectorAll('[data-choice]').find((b) => b.dataset.choice === id);

test('tap a value to add it: a number, or a gauge in one of the designs', async () => {
  chip('AFR').fire('pointerdown', at(0, 0));
  editor.el.querySelectorAll('.chip').forEach((c) => c.fire('pointerup', at(0, 0)));
  let q = await question();
  assert.equal(document.activeElement, choice(q, 'number'));
  choice(q, 'number').click();
  await until(() => custom.items.length === 4);
  assert.equal(custom.items[3].key, 'afr');
  assert.equal(custom.items[3].style, undefined);
  assert.ok(!hasText(editor.el, 'button', '+ AFR'), 'a value is on a page once');

  press(panel(), 'Remove');
  chip('AFR').fire('keydown', { key: 'a' });
  chip('AFR').fire('keydown', { key: 'Enter' });
  q = await question();
  choice(q, 'ring').click();
  await until(() => custom.items.length === 4);
  assert.equal(custom.items[3].style, 'both');
  assert.deepEqual(custom.items[3].look, { design: 'ring' });

  press(panel(), 'Remove');
  chip('AFR').fire('keydown', { key: ' ' });
  q = await question();
  assert.equal(document.activeElement, choice(q, 'ring'), 'the last choice');
  choice(q, 'classic').click();
  await until(() => custom.items.length === 4);
  assert.equal(custom.items[3].look, undefined, 'the design of the default look: it follows that');
});

test('the last choice is a number when the storage is blocked or holds nonsense', async () => {
  localStorage.setItem('canchecked.showAs', 'no such design');
  chip('AFR').fire('keydown', { key: 'Enter' });
  assert.equal(document.activeElement, choice(await question(), 'number'));
  document.activeElement.fire('keydown', { key: 'Escape' });
  await until(() => custom.items.length === 4);
  localStorage.blocked = true;
  press(panel(), 'Remove');
  chip('AFR').fire('keydown', { key: 'Enter' });
  choice(await question(), 'sport').click();
  await until(() => custom.items.length === 4);
});

// Drags a chip to a place and lets go there.
function dragChip(text, to, { cancel = false, drop = true } = {}) {
  const c = chip(text);
  c.fire('pointerdown', at(0, 600));
  c.fire('pointermove', at(1, 600));
  c.fire('pointermove', at(...to));
  if (drop) c.fire(cancel ? 'pointercancel' : 'pointerup', at(...to));
  return c;
}

test('drag something onto the screen to add it there', async () => {
  dragChip('Clock', [300, 260], { drop: false });
  const ghost = document.body.querySelector('.drag-ghost');
  assert.equal(ghost.hidden, false);
  assert.equal(ghost.style.left, '300px');
  await until(() => svgEl().querySelector('.dragging'), 'the place it gets');
  chip('Clock').fire('pointermove', at(300, 700));
  await until(() => !svgEl().querySelector('.dragging'), 'nothing while beside the screen');
  chip('Clock').fire('pointermove', at(300, 260));
  chip('Clock').fire('pointerup', at(300, 260));
  assert.equal(document.body.querySelector('.drag-ghost'), null);
  await until(() => custom.items.length === 4);
  const clock = custom.items[3];
  assert.deepEqual([clock.type, clock.seconds, clock.hour12], ['clock', false, false]);
  assert.ok(Math.abs(clock.x + clock.w / 2 - 300) < 25 && Math.abs(clock.y + clock.h / 2 - 260) < 25);

  press(panel(), 'Remove');
  dragChip('Clock', [300, 700]);
  dragChip('Clock', [300, 260], { cancel: true });
  await wait(5);
  assert.equal(custom.items.length, 3, 'beside the screen, or broken off: nothing');
  dragChip('Clock', [230, 130]);  // on RPM: where there is room
  await until(() => custom.items.length === 4);
  assert.ok(custom.items[3].y >= 194 || custom.items[3].y + custom.items[3].h <= 78);
});

// ---- dividing lines -----------------------------------------------------------------------------------

async function addLine(name) {
  const n = custom.items.length;
  chip(name).fire('keydown', { key: 'Enter' });
  await until(() => custom.items.length === n + 1, 'the line');
  return n;
}

test('a dividing line: added, moved between two items, made longer and removed', async () => {
  edit([
    { type: 'value', key: 'rpm', x: 78, y: 116, w: 156, h: 116, big: false, bar: false },
    { type: 'value', key: 'clt', x: 234, y: 116, w: 154, h: 116, big: false, bar: false },
  ]);
  const i = await addLine('Vertical line');
  assert.ok(hasText(panel(), 'h3', 'Vertical line'), 'without a question');
  assert.equal(custom.items[i].w, 4);
  assert.deepEqual(svgEl().querySelectorAll('.handle').map((g) => g.dataset.corner), ['n', 's']);
  const middle = () => custom.items[i].x + 2;
  drag(itemEl(i), [middle(), custom.items[i].y + 50], [235, custom.items[i].y + 50]);
  assert.equal(middle(), 234, 'on the edge of both');
  const [x, y, w, height] = rect(i);
  drag(corner('s'), [234, y + height], [234, y + height - 60]);
  assert.deepEqual([rect(i)[0], rect(i)[1], rect(i)[2]], [x, y, w]);
  assert.ok(rect(i)[3] < height);
  drag(itemEl(i), [234, y], [234, 600]);
  assert.equal(custom.items.length, 2);
  assert.deepEqual(toasts, ['The line removed. Undo brings it back.']);
});

test('the colour and thickness of a line follow the finger, as one step to undo', async () => {
  const i = await addLine('Horizontal line');
  const before = { ...custom.items[i] };
  const color = control(panel(), 'Colour of the line');
  for (const c of ['#111111', '#ff8c00']) {
    color.value = c;
    color.fire('input');
    assert.equal(svgEl().querySelector('.line-item').getAttribute('fill'), c.toUpperCase());
  }
  color.fire('change');
  assert.equal(custom.items[i].color, '#FF8C00');
  press(editor.el, 'Undo');
  assert.deepEqual(custom.items[i], before);

  tapLine(i);
  const slider = control(panel(), 'Thickness of the line');
  assert.deepEqual([slider.min, slider.max, slider.step].map(Number), [2, 20, 2]);
  for (const t of ['10', '16']) {
    slider.value = t;
    slider.fire('input');
    assert.ok(hasText(panel(), 'span', `Thickness: ${t} pixels`));
  }
  slider.fire('change');
  assert.equal(custom.items[i].h, 16);
  assert.ok(Math.abs(custom.items[i].y + 8 - (before.y + before.h / 2)) <= 1, 'around the same middle');
  // The next one is the same.
  const next = await addLine('Vertical line');
  assert.deepEqual([custom.items[next].w, custom.items[next].color], [16, before.color]);
  press(editor.el, 'Undo');
  press(editor.el, 'Undo');
  assert.deepEqual(custom.items[i], before);
});
const tapLine = (i) => drag(itemEl(i), [0, 0], [1, 1]);

test('Advanced: a line has a length, and may lie anywhere', async () => {
  press(editor.el, 'Advanced');
  const i = await addLine('Horizontal line');
  assert.throws(() => control(panel(), 'Height'), /No control/);
  enter(control(panel(), 'Length'), '300');
  enter(control(panel(), 'X'), '40');
  enter(control(panel(), 'Y'), '101');
  assert.deepEqual(rect(i), [40, 102, 300, 4]);
  enter(control(panel(), 'Length'), '4');
  assert.deepEqual(rect(i), [40, 102, 24, 4], 'it stays horizontal');
});

test('the most lines a page holds, apart from the other items', () => {
  edit(Array.from({ length: 12 }, (_, i) => ({ type: 'line', x: 100, y: 60 + i * 20, w: 200, h: 4, color: '#808080' })));
  assert.equal(chip('Horizontal line').disabled, true);
  assert.equal(chip('Clock').disabled, false);
  assert.ok(hasText(editor.el, 'p', 'A page holds at most 12 lines.'));
});

test('where the label of a number goes', () => {
  tap(1);
  const group = () => control(panel(), 'Place of the label');
  assert.equal(group().querySelector('.on').textContent, 'Middle');
  press(group(), 'Right');
  assert.equal(custom.items[1].labelAlign, 'right');
  const label = () => itemEl(1).querySelectorAll('text').find((t) => t.textContent === 'CLT');
  assert.match(label().style.cssText, /text-anchor:end/);
  press(group(), 'Middle');
  assert.ok(!('labelAlign' in custom.items[1]), 'as the dashboard stores it');
  press(panel(), 'Gauge');
  assert.throws(group, /No control/, 'a dial has its label inside');
});

test('a full page, a page without room, and nothing left to add', async () => {
  edit([{ type: 'value', key: 'rpm', x: 68, y: 68, w: 330, h: 330, big: true, bar: false }]);
  chip('CAN status').fire('keydown', { key: 'Enter' });
  await until(() => custom.items.length === 2 || toasts.length);
  edit([{ type: 'value', key: 'rpm', x: 0, y: 0, w: 466, h: 466, big: true, bar: false }]);
  toasts.length = 0;
  chip('Clock').fire('keydown', { key: 'Enter' });
  await until(() => toasts.length);
  assert.deepEqual(toasts, ['No free room on the screen. Make items smaller, or use Advanced.']);

  edit(Array.from({ length: 12 }, (_, i) => ({ type: 'value', key: 'rpm', x: i * 30, y: 0, w: 30, h: 30 })), 'free');
  assert.ok(hasText(editor.el, 'p', 'A page holds at most 12 items.'));
  assert.equal(chip('Clock').disabled, true);
  chip('Clock').fire('keydown', { key: 'Enter' });
  await until(() => toasts.length === 2);
  assert.equal(toasts[1], 'A page holds at most 12 items.');

  edit([...['rpm', 'clt', 'afr'].map((key, i) => ({ type: 'value', key, x: 0, y: i * 60, w: 60, h: 40 })),
    { type: 'status', x: 200, y: 0, w: 60, h: 20 }, { type: 'clock', x: 200, y: 60, w: 60, h: 24 }], 'free');
  assert.ok(hasText(editor.el, 'p', /^Every value of the value list is on this page\./));
});

// ---- the two modes ---------------------------------------------------------------------------------

test('Advanced lets items overlap; back to Easy they are put in order', async () => {
  press(editor.el, 'Easy');
  press(editor.el, 'Advanced');
  assert.equal(custom.mode, 'free');
  assert.match(help(), /^Place and size freely/);
  press(editor.el, 'Easy');
  assert.equal(custom.mode, 'easy', 'nothing to put in order');
  press(editor.el, 'Advanced');
  drag(itemEl(1), [150, 270], [152, 120]);
  assert.deepEqual(rect(1), [100, 82, 116, 78], 'where the finger left it');
  assert.ok(svgEl().querySelector('.warn'));

  press(editor.el, 'Easy');
  let q = await question();
  assert.match(q.textContent, /One item gets a new place, smaller if needed: CLT\./);
  press(q, 'Cancel');
  await wait(5);
  assert.equal(custom.mode, 'free');
  press(editor.el, 'Easy');
  press(q = await question(), 'Tidy up');
  await until(() => custom.mode === 'easy');
  assert.notDeepEqual(rect(1), [100, 82, 116, 78]);
  assert.match(help(), /^Drag to move/);
});

test('a page too full for Easy stays in Advanced', () => {
  edit(Array.from({ length: 12 }, () => ({ type: 'value', key: 'rpm', x: 0, y: 0, w: 400, h: 400 })), 'free');
  press(editor.el, 'Easy');
  assert.deepEqual(toasts, ['There is not enough room for every item in Easy mode. Remove some first, or stay in Advanced.']);
  assert.equal(custom.mode, 'free');
});

test('Advanced: place and size as numbers, and what lies on top', () => {
  press(editor.el, 'Advanced');
  tap(0);
  enter(control(panel(), 'X'), '21');
  enter(control(panel(), 'Width'), '9999');
  assert.deepEqual(rect(0), [0, 78, 466, 116]);
  enter(control(panel(), 'Height'), 'x');
  assert.equal(control(panel(), 'Height').value, '116');
  assert.equal(byText(panel(), 'button', 'Backward').disabled, true);
  press(panel(), 'Forward');
  assert.equal(custom.items[1].key, 'rpm');
  assert.ok(hasText(panel(), 'h3', 'RPM'), 'still selected');
  press(panel(), 'Backward');
  assert.equal(custom.items[0].key, 'rpm');
  assert.ok(hasText(editor.el, 'p', '1 item sticks out of the screen: the corners of the round screen are not visible.'));
});

test('values the profile does not have are marked', () => {
  edit([{ type: 'value', key: '5:X', x: 116, y: 78, w: 100, h: 60 }]);
  assert.ok(svgEl().querySelector('.missing'));
  assert.ok(hasText(editor.el, 'p', /^1 value is not in the CAN data of this profile/));
  edit([{ type: 'value', key: '5:X', x: 116, y: 78, w: 100, h: 60 }, { type: 'value', key: '5:X', x: 116, y: 178, w: 100, h: 60 }]);
  assert.ok(hasText(editor.el, 'p', /^2 values are not in the CAN data/));
});

test('a value that is off is marked too: the screen does not show it', () => {
  edit([{ type: 'value', key: 'oil_press', x: 116, y: 78, w: 100, h: 60 }, { type: 'value', key: 'rpm', x: 116, y: 178, w: 100, h: 60 }]);
  assert.ok(itemEl(0).querySelector('.missing'));
  assert.ok(!itemEl(1).querySelector('.missing'));
  assert.ok(hasText(editor.el, 'p', '1 value is off in the value list (orange outline): the screen leaves it out.'));
  assert.ok(!hasText(editor.el, 'p', /not in the CAN data/));
  tap(0);
  assert.ok(hasText(panel(), 'option', 'Oil P (off in the value list)'));
});

test('a gauge of which every value is missing says why; one with a value left does not', () => {
  const gauge = (parts, key = '5:X') => edit([{ type: 'value', key, x: 98, y: 98, w: 232, h: 232, style: 'both', look: { design: 'halves' }, parts }]);
  const why = () => editor.el.querySelector('.banner')?.textContent;
  gauge([{}, { key: 'oil_press' }]);
  assert.equal(why(), 'The gauge with X and Oil P is empty. The profile in use does not say where X is in the messages of your ECU. '
    + 'Choose the profile of your ECU on the Profiles tab, or upload its DBC file there. Oil P is off in the value list below: turn it on there.');
  assert.ok(!hasText(editor.el, 'p', /orange outline/), 'said once');
  gauge([], 'oil_press');
  assert.equal(why(), 'The gauge with Oil P is empty. Oil P is off in the value list below: turn it on there.');
  gauge([{}, { key: 'clt' }]);
  assert.equal(why(), undefined);
  assert.ok(hasText(editor.el, 'p', /^1 value is not in the CAN data/));
  edit([{ type: 'value', key: '5:X', x: 98, y: 98, w: 232, h: 232, style: 'both' }]);
  assert.equal(why(), undefined, 'a gauge with one value is drawn');
});

// ---- the panel of an item ----------------------------------------------------------------------------

test('a number: which value, big, and a bar with its ends', () => {
  tap(1);
  enter(control(panel(), 'Value'), 'afr');
  assert.equal(custom.items[1].key, 'afr');
  control(panel(), 'Big number').click();
  assert.equal(custom.items[1].big, true);
  control(panel(), 'Bar').click();
  assert.deepEqual([custom.items[1].barMin, custom.items[1].barMax], [0, 100], 'the scale of the value');
  enter(control(panel(), 'Bar start'), '10');
  enter(control(panel(), 'Bar end'), '20.5');
  assert.deepEqual([custom.items[1].barMin, custom.items[1].barMax], [10, 20.5]);
  assert.ok(itemEl(1).querySelector('.bar'));
  Object.assign(custom.items[1], { zoneLow: 11, zoneHigh: 14, middle: 12 });
  enter(control(panel(), 'Value'), 'clt');
  const { barMin, barMax, zoneLow, zoneHigh, middle } = custom.items[1];
  assert.deepEqual([barMin, barMax, zoneLow, zoneHigh, middle], [0, 100, undefined, undefined, undefined], 'nothing of the other value');
  custom.items[1].key = '5:X';
  editor.setCustom(custom, false);
  assert.ok(hasText(panel(), 'option', 'X (not in the value list)'));
  assert.ok(hasText(panel(), 'p', /pixels; the grid is 19 pixels, the smallest size 60 × 40\.$/));
});

test('the clock: its settings, and where the dashboard has the time from', async () => {
  edit([{ type: 'clock', x: 136, y: 200, w: 194, h: 60, seconds: false, hour12: false }]);
  time = async () => ({ valid: true, now: Date.now(), source: 'phone', zone: 'Europe/Amsterdam', rtc: true, rtcKept: false });
  tap(0);
  control(panel(), 'Seconds').click();
  control(panel(), '12-hour clock').click();
  assert.deepEqual([custom.items[0].seconds, custom.items[0].hour12], [true, true]);
  assert.match(svgEl().querySelector('.clock-text').textContent, /^\d+:\d\d:\d\d [AP]M$/);
  await until(() => hasText(panel(), 'p', /^The dashboard's time: \d\d:\d\d, from your phone, time zone Europe\/Amsterdam\. Its clock chip had no time/));
  svgEl().querySelector('.clock-text').textContent = '';
  await until(() => svgEl().querySelector('.clock-text').textContent, 'the clock to tick');

  time = async () => ({ valid: false });
  control(panel(), 'Seconds').click();
  await until(() => hasText(panel(), 'p', /^The dashboard does not know the time yet\./));
  time = async () => { throw new Error('offline'); };
  control(panel(), 'Seconds').click();
  await until(() => hasText(panel(), 'p', /^The dashboard gets the time from your phone/));
});

test('a gauge: its design, and one look for all', () => {
  tap(0);
  press(panel(), 'Gauge + number');
  assert.equal(custom.items[0].style, 'both');
  assert.ok(itemEl(0).querySelector('.gauge'));
  assert.ok(hasText(panel(), 'div', /^The default look \(Classic\)/));
  choice(panel(), 'classic').click();
  assert.equal(custom.items[0].look, undefined, 'the same design: nothing changes');
  choice(panel(), 'ring').click();
  assert.deepEqual(custom.items[0].look, { design: 'ring' });
  assert.ok(hasText(panel(), 'div', /^Its own look: Ring\.$/));

  tap(1);
  press(panel(), 'Gauge');
  tap(0);
  press(panel(), 'Use this look for all gauges on this page');
  assert.deepEqual(custom.items[1].look, { design: 'ring' });
  assert.deepEqual(toasts, ['All 2 gauges on this page have this look now.']);
  press(panel(), 'Make this the default look');
  assert.deepEqual(defaultLook, { design: 'ring' });
  assert.deepEqual([custom.items[0].look, custom.items[1].look], [undefined, undefined], 'both follow the default now');
  press(editor.el, 'Undo');
  assert.deepEqual([custom.items[0].look, defaultLook], [{ design: 'ring' }, { design: 'classic' }], 'Undo: also for the other pages');
  press(panel(), 'Make this the default look');

  choice(panel(), 'sport').click();
  press(panel(), 'Use the default look');
  assert.equal(custom.items[0].look, undefined);
  press(panel(), 'Reset to design defaults');
  assert.deepEqual(custom.items[0].look, { design: 'ring' });
  assert.ok(hasText(panel(), 'div', 'Its own look: Ring, the same as the default look.'));
  press(panel(), 'Use the default look');
  tap(1);
  choice(panel(), 'vintage').click();
  tap(0);
  press(panel(), 'Use this look for all gauges on this page');
  assert.equal(custom.items[1].look, undefined, 'the default look for both');
  press(panel(), 'Number');
  assert.equal(custom.items[0].style, undefined);
});

test('the colours and options of a gauge; a colour picked is one step to undo', async () => {
  tap(0);
  press(panel(), 'Gauge');
  const details = panel().querySelector('.look-details');
  details.open = true;
  await wait(5);
  const look = () => custom.items[0].look;
  const steps = changes;
  const needle = control(panel(), 'Needle');
  for (const c of ['#111111', '#222222']) {
    needle.value = c;
    needle.fire('input');
  }
  needle.fire('change');
  assert.equal(look().colors.needle, '#222222');
  assert.equal(changes, steps + 3);
  assert.equal(panel().querySelector('.look-details').open, true, 'stays open');
  assert.ok(panel().querySelector('.own-mark'));

  // How much the dial hides: half see-through, and gone.
  const slide = (to) => enter(control(panel(), 'Dial: how much it hides'), to);
  assert.equal(control(panel(), 'Dial: how much it hides').value, '0', 'Classic has none');
  slide(60);
  assert.deepEqual(look().opacity, { face: 60 });
  assert.match(look().colors.face, /^#/);
  assert.ok(hasText(panel(), '.amount', '60 %'));
  slide(100);
  assert.equal(look().opacity, undefined);
  assert.ok(hasText(panel(), '.amount', 'Full'));
  slide(0);
  assert.equal(look().colors.face, undefined);
  press(panel(), '180°');
  for (const name of ['Scale numbers', 'Minor ticks']) byText(panel(), '.switch', name).querySelector('input').click();
  press(panel(), 'Thick');
  assert.equal(look().arc, '180');
  assert.equal(look().needle, 'thick');
  assert.ok('scaleNumbers' in look() && 'minorTicks' in look());
  choice(panel(), 'segments').click();
  assert.ok(hasText(panel(), 'span', 'Band thickness'));
  press(panel(), 'Thin');
  assert.equal(look().band, 'thin');
});

test('a design on a plate: what can be chosen of it', () => {
  edit([{ type: 'value', key: 'clt', x: 98, y: 98, w: 232, h: 232, style: 'both' }]);
  tap(0);
  const item = () => custom.items[0];
  choice(panel(), 'zones').click();
  assert.deepEqual(item().look, { design: 'zones' });
  assert.ok(itemEl(0).querySelector('.plate-text'));
  assert.ok(!hasText(panel(), 'span', 'Scale numbers') && hasText(panel(), 'span', 'Pointer'));
  const low = () => control(panel(), 'Low zone ends at (°C)');
  assert.equal(low().value, '');
  assert.equal(low().placeholder, '25.9', 'where it is by itself');
  enter(low(), 60);
  enter(control(panel(), 'High zone starts at (°C)'), 95.5);
  assert.deepEqual([item().zoneLow, item().zoneHigh], [60, 95.5]);
  enter(low(), '');
  assert.ok(!('zoneLow' in item()));

  const rim = control(panel(), 'Rim: shown');
  assert.equal(rim.checked, true);
  rim.click();
  assert.equal(item().look.colors.rim, 'none');
  assert.equal(control(panel(), 'Rim: shown').checked, false);

  choice(panel(), 'middle').click();
  enter(control(panel(), 'Middle: the arc starts here (°C)'), 90);
  assert.equal(item().middle, 90);
  assert.deepEqual(peaks, []);
  choice(panel(), 'peak').click();
  assert.deepEqual(peaks, ['clt'], 'the value keeps its peak');
  choice(panel(), 'level').click();
  assert.ok(!hasText(panel(), 'span', 'Arc') && !hasText(panel(), 'span', 'Band thickness'));
  choice(panel(), 'rolling').click();
  assert.ok(hasText(panel(), '.switch', /Scale numbers/));
});

test('a design with more values: which they are, and how each looks', () => {
  edit([{ type: 'value', key: 'rpm', x: 98, y: 98, w: 232, h: 232, style: 'gauge' }]);
  tap(0);
  const item = () => custom.items[0];
  choice(panel(), 'halves').click();
  assert.equal(item().style, 'both');
  assert.deepEqual(item().parts, [{}, { key: 'clt' }, { key: 'afr' }], 'filled with what there is');
  assert.ok(!hasText(editor.el, 'button', /^\+ (RPM|CLT|AFR)$/), 'they are on the page');
  assert.equal(panel().querySelectorAll('.gauge-value').length, 3);
  assert.ok(!hasText(panel(), 'button', 'Gauge') && hasText(panel(), 'button', 'Gauge + number'));
  assert.ok(!hasText(panel(), 'button', 'Make this the default look'));

  const right = control(panel(), 'Right: value');
  enter(right, '');
  assert.deepEqual(item().parts, [{}, { key: 'clt' }]);
  assert.ok(hasText(editor.el, 'button', '+ AFR'));
  enter(control(panel(), 'Left: label'), 'Water');
  enter(control(panel(), 'Left: Scale from'), '40');
  const color = control(panel(), 'Left: colour');
  enter(color, '#112233');
  assert.deepEqual(item().parts[1], { key: 'clt', label: 'Water', color: '#112233', gaugeMin: 40 });
  enter(control(panel(), 'Left: Scale from'), '');
  assert.ok(!('gaugeMin' in item().parts[1]));
  enter(control(panel(), 'Left: value'), 'afr');
  assert.deepEqual(item().parts[1], { key: 'afr', color: '#112233' }, 'the label was that of another value');
  enter(control(panel(), 'Large number: value'), 'clt');
  assert.equal(item().key, 'clt');

  choice(panel(), 'rings').click();
  assert.deepEqual(item().parts, [{}, { key: 'afr', color: '#112233' }], 'they stay with the next design');
  choice(panel(), 'ring').click();
  assert.ok(!('parts' in item()));
  press(editor.el, 'Undo');
  assert.equal(item().parts[1].key, 'afr');
});

test('a G-meter: one on a page, with its settings and colours', () => {
  edit([]);
  chip('G-meter').fire('keydown', { key: 'Enter' });
  const item = () => custom.items[0];
  assert.equal(item().type, 'gmeter');
  assert.ok(!hasText(editor.el, 'button', '+ G-meter'), 'there is one');
  assert.ok(hasText(panel(), 'h3', 'G-meter'));
  assert.ok(svgEl().querySelectorAll('.plate-text').length >= 5, 'the number and the most in each direction');
  press(panel(), '1.5 g');
  assert.equal(item().range, 1.5);
  enter(control(panel(), 'Length of the trail'), '0');
  assert.equal(item().trail, 0);
  assert.ok(hasText(panel(), 'span', 'Trail: none'));
  const ball = control(panel(), 'Ball');
  enter(ball, '#00FF00');
  assert.deepEqual(item().look, { colors: { needle: '#00FF00' } });
  press(editor.el, 'Undo');
  assert.ok(!('look' in item()));
});

test('a graph: its value, time, scale and dashed line, and the other plate', () => {
  edit([]);
  chip('Graph').fire('keydown', { key: 'Enter' });
  const item = () => custom.items[0];
  assert.equal(item().type, 'graph');
  assert.equal(item().seconds, 30);
  assert.ok(hasText(editor.el, 'button', '+ RPM'), 'its value can be on the page as well');
  assert.ok(svgEl().querySelector('.graph-line'));
  enter(control(panel(), 'Value'), 'afr');
  assert.equal(item().key, 'afr');
  enter(control(panel(), 'Time'), '45');
  assert.equal(item().seconds, 45);
  enter(control(panel(), 'Scale from'), '10');
  enter(control(panel(), 'Scale to'), '9');
  assert.deepEqual([item().min, item().max], [10, undefined], 'not upside down');
  enter(control(panel(), 'Scale to'), '20');
  assert.equal(item().max, 20);
  enter(control(panel(), 'Scale from'), '');
  assert.ok(!('min' in item()));
  press(panel(), 'A number');
  assert.ok(Number.isFinite(item().helpAt));
  enter(control(panel(), 'Dashed line at'), '14.7');
  assert.equal(item().helpAt, 14.7);
  press(panel(), 'A value');
  assert.equal(item().helpKey, 'clt');
  assert.ok(!('helpAt' in item()));
  press(panel(), 'None');
  assert.ok(!('helpKey' in item()));

  Object.assign(item(), { x: 2, y: 2, w: 462, h: 462 });
  press(panel(), 'Rectangle');
  assert.equal(item().wide, true);
  assert.ok(item().w < 462, 'its corners would be off the round screen');
  enter(control(panel(), 'Value'), 'rpm');
  assert.ok(!('max' in item()), 'the scale was that of another value');
});

test('a correction map: what it shows, what it measures and when a reading counts', async () => {
  fahrenheit = true;
  edit([]);
  chip('Correction map').fire('keydown', { key: 'Enter' });
  const item = () => custom.items[0];
  assert.equal(item().type, 'map');
  assert.ok(hasText(panel(), 'h3', 'Correction map') && panel().querySelector('.warn-text').textContent.startsWith('Nothing is collected'));
  assert.ok(svgEl().querySelectorAll('.map-cell').length === 36, 'a preview of 6 x 6');
  enter(control(panel(), 'Cells on the screen'), '4');
  assert.equal(item().cells, 4);
  assert.equal(svgEl().querySelectorAll('.map-cell').length, 16);
  press(panel(), '+5 %');
  assert.equal(item().shows, 'percent');
  const texts = svgEl().querySelectorAll('.plate-text').map((t) => t.textContent);
  assert.ok(texts.some((t) => /^[+-]?\d+ %$/.test(t)) && texts.some((t) => /^\+\d+$/.test(t)), texts.join());

  enter(control(panel(), 'From the bottom to the top'), 'clt');
  assert.equal(item().up.key, 'clt');
  assert.deepEqual(item().up.points.slice(0, 3), [0, 5, 10], 'the points of another value');
  enter(control(panel(), 'Mixture above'), '19');
  assert.ok(!('low' in item()), 'not above the other end');
  enter(control(panel(), 'Mixture above'), '11');
  assert.equal(item().low, 11);
  enter(control(panel(), 'Mixture above'), '');
  assert.ok(!('low' in item()));
  enter(control(panel(), 'Seconds in the same cell'), '1.5');
  assert.equal(item().stayMs, 1500);
  enter(control(panel(), 'Seconds in the same cell'), '9');
  assert.equal(item().stayMs, 1500, 'five at most');
  assert.equal(control(panel(), 'Warm from').value, '158', 'in the unit that is shown');
  enter(control(panel(), 'Warm from'), '140');
  assert.equal(Math.round(item().warmFrom), 60);
  press(panel(), 'A number');
  assert.equal(item().targetAt, 14.7);
  press(panel(), 'A value');
  assert.ok(!('targetAt' in item()));
  assert.ok(hasText(panel(), 'div', 'Some ECUs correct the mixture themselves while you drive. Choose the form that yours sends, or leave this off: then it does not count.'));
  enter(control(panel(), 'Value of the lambda correction'), '5:X');
  press(panel(), 'Factor around 1');
  assert.deepEqual([item().trim, item().trimForm], ['5:X', 'factor']);
  assert.ok(mapsChanged > 5);
  press(panel(), 'Show the whole map…');
  assert.equal(wholeMap, 1);

  Object.assign(item(), { x: 2, y: 2, w: 462, h: 462 });
  press(panel(), 'Rectangle');
  assert.ok(item().wide && item().w < 462);
  press(editor.el, 'Undo');
  assert.equal(item().wide, false);
});

test('the points of a map: as many as wanted, by hand or spread evenly', async () => {
  edit([]);
  chip('Correction map').fire('keydown', { key: 'Enter' });
  const item = () => custom.items[0];
  const dialog = () => document.body.querySelector('.dialog');
  const inputs = () => dialog().querySelectorAll('.map-points input');
  const type = (i, text) => { inputs()[i].value = text; inputs()[i].fire('input'); };
  const change = () => byText(panel(), 'button', 'Change…').click();
  change();
  assert.equal(inputs().length, 16);
  enter(control(dialog(), 'How many'), '4');
  type(0, '800');
  type(3, '6800');
  press(dialog(), 'Spread evenly from the first to the last');
  assert.deepEqual(inputs().map((i) => i.value), ['800', '2800', '4800', '6800']);
  type(1, '4900');
  press(dialog(), 'Use these');
  assert.ok(hasText(dialog(), 'p', 'Every point has to be higher than the one before it.'));
  type(1, '1500,5');
  press(dialog(), 'Use these');
  await until(() => !dialog(), 'the dialog to close');
  await until(() => item().across.points.length === 4, 'the points');
  assert.deepEqual(item().across, { key: 'rpm', points: [800, 1500.5, 4800, 6800] });
  change();
  enter(control(dialog(), 'How many'), '5');
  assert.equal(inputs()[4].value, '8800', 'it goes on as the last two did');
  type(2, 'x');
  press(dialog(), 'Use these');
  assert.ok(hasText(dialog(), 'p', 'Every point needs a number.'));
  press(dialog(), 'Cancel');
  await wait(5);
  assert.equal(item().across.points.length, 4);
});

test('a text: what the screen does not have is said while it is typed', () => {
  edit([]);
  chip('Text').fire('keydown', { key: 'Enter' });
  const item = () => custom.items[0];
  assert.equal(item().type, 'text');
  assert.ok(!panel().querySelector('.warn-text') || panel().querySelector('.warn-text').hidden);
  const input = control(panel(), 'Text');
  input.value = 'Café 90°C';
  input.fire('input');
  assert.match(panel().querySelector('.warn-text').textContent, /does not have é and leaves it out/);
  assert.equal(svgEl().querySelector('.art-text').textContent, 'Caf 90°C');
  enter(input, 'it’s hot');
  assert.equal(item().text, "it's hot");
  enter(control(panel(), 'Text'), '');
  assert.equal(item().text, "it's hot", 'an item needs a text');
  press(panel(), 'Left');
  assert.equal(item().align, 'left');
  enter(control(panel(), 'Opacity'), '40');
  assert.equal(item().opacity, 40);
  enter(control(panel(), 'Opacity'), '100');
  assert.ok(!('opacity' in item()));
});

test('an icon: which one, and its colour', () => {
  edit([]);
  chip('Icon').fire('keydown', { key: 'Enter' });
  const item = () => custom.items[0];
  assert.equal(item().icon, 'oil');
  panel().querySelectorAll('.icon-tile').find((b) => b.getAttribute('aria-label') === 'Turbo').click();
  assert.equal(item().icon, 'turbo');
  enter(control(panel(), 'Colour'), '#ffb000');
  assert.equal(item().color, '#FFB000');
  assert.ok(svgEl().querySelector('.art-icon'));
  assert.ok(!hasText(editor.el, 'button', '+ Picture'), 'none without the uploaded pictures');
});

// ---- around the items --------------------------------------------------------------------------------

test('the shift lights are drawn over the items, and the background hears where they are', () => {
  shift = [{ kind: 'disc', x: 233, y: 20, r: 8, color: '#00FF00' }];
  custom = { mode: 'easy', w: 233, h: 233, items: [{ type: 'status', x: 60, y: 100, w: 100, h: 20 }, { type: 'line', x: 60, y: 90, w: 100, h: 4, color: '#808080' }] };
  editor.setCustom(custom, true);
  const dot = svgEl().querySelector('.shift-dot');
  assert.deepEqual(['cx', 'cy', 'r'].map((k) => Number(dot.getAttribute(k))), [233, 20, 8]);
  assert.equal(svgEl().querySelector('.shift-guide').getAttribute('transform'), 'scale(0.5 0.5)', 'in the pixels of the page');
  assert.deepEqual(backdrops.at(-1), [{ x: 120, y: 200, w: 200, h: 40 }], 'in the pixels of the screen');
});

test('an editor without its options still works', async () => {
  const plain = createLayoutEditor({ screen: { w: 240, h: 320 }, toast() {}, onChange() {}, describe: (key) => LABELS[key], values: () => [] });
  plain.setCustom({ items: [{ type: 'clock', x: 10, y: 10, w: 100, h: 40 }, { type: 'value', key: 'rpm', x: 10, y: 100, w: 100, h: 100, style: 'both' }], mode: 'free' }, true);
  const g = plain.el.querySelectorAll('.item');
  assert.equal(g.length, 2);
  g[0].fire('pointerdown', at(0, 0));
  plain.el.querySelector('.editor').fire('pointerup', at(0, 0));
  assert.ok(hasText(plain.el, 'h3', 'Clock'));
  assert.ok(!hasText(plain.el, 'p', 'Asking the dashboard for its time…'));
});
