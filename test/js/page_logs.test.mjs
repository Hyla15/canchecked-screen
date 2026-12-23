// The Logs tab (web/js/pages/logs.js and maps_card.js) against the mock server, and what the Display tab asks before
// a map starts again.

import assert from 'node:assert/strict';
import { after, afterEach, before, beforeEach, test } from 'node:test';

import { byText, hasText, press, until } from './fake_browser.mjs';
import { pageBench, startDashboard } from './mock_dashboard.mjs';
import { NEW_MAP } from '../../web/js/model/correction_map.js';
import * as display from '../../web/js/pages/display.js';
import * as logs from '../../web/js/pages/logs.js';
import { mapText } from '../../web/js/pages/maps_card.js';

let dash;
let bench;
let view;
let original;
const JSON_TYPE = { 'Content-Type': 'application/json' };
const put = (config) => dash.real(`${dash.base}/api/screen`, { method: 'PUT', body: JSON.stringify(config), headers: JSON_TYPE });
const stored = async () => (await (await dash.real(`${dash.base}/api/maps`)).json()).maps;
const withMap = (more = {}) => ({ ...original, pages: [original.pages[0], {
  layout: 'custom', assign: 'auto', settings: {}, custom: { mode: 'easy', w: 466, h: 466, items: [{ type: 'map', x: 78, y: 78, w: 310, h: 310, ...structuredClone(NEW_MAP), ...more }] },
}] });
before(async () => {
  dash = await startDashboard();
  original = (await (await fetch('/api/screen')).json()).config;
});
after(() => dash.stop());
beforeEach(async () => {
  await put(original);
  for (const { id } of await stored()) await dash.real(`${dash.base}/api/maps/${id}`, { method: 'DELETE', headers: JSON_TYPE });
  bench = pageBench(dash);
  ({ view } = bench);
});
afterEach(() => bench.close());

test('without a map it says how to get one', async () => {
  await bench.open(logs);
  assert.ok(hasText(view, 'p', 'There is no map on a page yet. It shows per cell of RPM and throttle how far the measured mixture was off, and collects that while you drive.'));
  press(view, 'To the Display tab');
  assert.deepEqual(bench.navigated, ['display']);
});

test('the whole map, with the readings of every cell, also when the screen shows a part', async () => {
  await put(withMap({ cells: 2 }));
  await bench.open(logs);
  const table = view.querySelector('.map-table');
  const rows = table.querySelectorAll('tr');
  assert.equal(rows.length, 17);
  assert.ok(rows.every((r) => r.children.length === 17));
  assert.deepEqual(rows[0].children.map((c) => c.textContent).slice(0, 3), ['↑ / →', '500', '1000']);
  assert.equal(rows[1].children[0].textContent, '100', 'the highest is on top');
  const [map] = await stored();
  const counts = table.querySelectorAll('td small').map((s) => Number(s.textContent));
  assert.equal(counts.length, map.cells.length);
  assert.equal(counts.reduce((a, b) => a + b), map.cells.reduce((n, c) => n + c[3], 0));
  const factor = table.querySelector('td b').textContent;
  assert.match(factor, /^[01]\.\d\d$/);
  press(view, 'Measured');
  assert.match(view.querySelector('td b').textContent, /^1\d\.\d$/);
  press(view, '+5 %');
  assert.match(view.querySelector('td b').textContent, /^([+-]\d+|0)$/);
  assert.equal((await (await fetch('/api/screen')).json()).config.pages[1].custom.items[0].shows, 'factor', 'the page stays as it was');
});

test('clearing asks first, and says when to do it', async () => {
  await put(withMap());
  await bench.open(logs);
  press(view, 'Clear…');
  const dialog = await bench.dialog();
  assert.match(dialog.textContent, /cannot be undone.*after you changed the VE table in the ECU/);
  press(dialog, 'Cancel');
  assert.ok((await stored())[0].cells.length > 0);
  press(view, 'Clear…');
  press(await bench.dialog(), 'Clear');
  await bench.toasted('Cleared');
  assert.equal((await stored())[0].cells.length, 0);
  await until(() => byText(view, 'button', 'Clear…').disabled, 'an empty map');
});

test('copied as a table for a spreadsheet, also a Dutch one', async () => {
  await put(withMap());
  await bench.open(logs);
  const copied = [];
  Object.defineProperty(globalThis.navigator, 'clipboard', { configurable: true, value: { writeText: async (t) => { copied.push(t); } } });
  press(view, 'Copy the numbers');
  await bench.toasted('Copied the numbers');
  press(view, '1,05');
  press(view, 'Copy the numbers');
  press(view, 'Copy the counts');
  await until(() => copied.length === 3, 'the copies');
  const cells = copied.map((t) => t.split('\n').map((line) => line.split('\t')));
  for (const table of cells) assert.ok(table.length === 17 && table.every((line) => line.length === 17));
  const at = cells[0].findIndex((line, i) => i > 0 && line.slice(1).some(Boolean));
  const column = cells[0][at].findIndex((c, i) => i > 0 && c);
  assert.match(cells[0][at][column], /^[01]\.\d{3}$/);
  assert.equal(cells[1][at][column], cells[0][at][column].replace('.', ','));
  assert.match(cells[2][at][column], /^\d+$/);
  delete globalThis.navigator.clipboard;
  const name = () => ({ label: '=HYPERLINK("x")', unit: '', decimals: 1, shown: (v) => v });
  assert.match(mapText({ o: NEW_MAP, cells: Array.from({ length: 256 }, () => ({ count: 0, corrected: 0 })), shows: 'factor', name }), /^'=HYPERLINK/);
});

test('other points start the map again, and that is asked before saving', async () => {
  await put(withMap());
  const before = (await stored())[0];
  sessionStorage.setItem('draft.display', JSON.stringify({
    base: (await (await fetch('/api/screen')).json()).config,
    draft: (await put(withMap()), { ...(await (await fetch('/api/screen')).json()).config, ...withMap({ across: { key: 'rpm', points: [1000, 2000, 3000, 4000] } }) }),
    selected: 1,
  }));
  await bench.open(display);
  const save = () => press(document.body.querySelector('.savebar'), 'Save');
  save();
  let dialog = await bench.dialog();
  assert.match(dialog.textContent, /Start the map again\?.*\(\d+ readings\) does not fit that and is cleared/);
  press(dialog, 'Cancel');
  assert.equal(dash.asked('PUT /api/screen').length, 0);
  save();
  dialog = await bench.dialog();
  press(dialog, 'Save and start again');
  await bench.toasted('Saved');
  assert.deepEqual(dash.asked(`DELETE /api/maps/${before.id}`).length, 1);
  const now = await stored();
  assert.ok(!now.some((m) => m.id === before.id));
});
