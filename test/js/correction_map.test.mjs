// The correction map in the browser (web/js/model/correction_map.js, map_panel.js, map_items.js): the same as on the
// dashboard (dashcore/correction_map.h, map_panel.h), and what happens to it when the settings change.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { root } from '../../tools/cli.mjs';
import { buildMapTrace } from '../../tools/map_trace.mjs';
import { mapId } from '../../tools/mock_maps.mjs';
import {
  MAP_CELLS, MAP_POINTS, MAP_SPAN, MAX_MAPS, MOST_STAY_MS, NEW_MAP, STOICH_PETROL, correctionMap, defaultPoints, evenPoints, mapKey, mapKeys, mapOptions,
  mapWindow, mixtureUnit, validPoints,
} from '../../web/js/model/correction_map.js';
import { MAX_OF, fitsEasy, isFull, itemSummary, minSize, normalizeCustom, normalizeItem } from '../../web/js/model/custom_layout.js';
import { DESIGN_DEFAULTS } from '../../web/js/model/gauge_design.js';
import { keysOf } from '../../web/js/model/gauge_values.js';
import { differentMaps, firstMap, mapNotes, restartedMaps, shareRules, tooManyMaps } from '../../web/js/model/map_items.js';
import { MIN_WIDE_MAP, mapPanelPlace } from '../../web/js/model/map_panel.js';
import { isUsed, removeDifference, usedKeys } from '../../web/js/model/own_values.js';
import { numberCell, safeCell } from '../../web/js/model/table_text.js';

const SCREEN = { w: 466, h: 466, round: true };
const cpp = (name) => readFileSync(join(root, 'lib/dashcore/src/dashcore', name), 'utf8');
const item = (more = {}) => normalizeItem({ type: 'map', x: 77, y: 77, w: 312, h: 312, ...more });
const page = (...items) => ({ layout: 'custom', assign: 'auto', settings: {}, custom: { mode: 'free', w: 466, h: 466, items } });
const cfgOf = (...items) => ({ values: [{ key: 'rpm' }], pages: items.map((it) => page(it)) });

test('the shared examples are up to date (node tools/map_trace.mjs)', () => {
  assert.equal(readFileSync(join(root, 'test/fixtures/correction_map.json'), 'utf8').trim(), JSON.stringify(buildMapTrace()));
});

test('the limits, the defaults and the colours are those of the firmware', () => {
  const layout = cpp('custom_layout.h');
  assert.match(layout, new RegExp(`kMaxCustomMaps = ${MAX_OF.map};`));
  assert.match(layout, new RegExp(`kMaxMaps = ${MAX_MAPS};`));
  assert.match(layout, new RegExp(`kMinCells = ${MAP_CELLS[0]}, kMaxCells = ${MAP_CELLS.at(-1)};`));
  assert.match(layout, new RegExp(`kMinSpan = ${MAP_SPAN.min}, kMaxSpan = ${MAP_SPAN.max};`));
  assert.match(layout, new RegExp(`kMinWideW = ${MIN_WIDE_MAP.w}, kMinWideH = ${MIN_WIDE_MAP.h};`));
  assert.match(layout, new RegExp(`uint8_t cells = ${NEW_MAP.cells};`));
  assert.match(layout, new RegExp(`float span = ${NEW_MAP.span};`));
  const map = cpp('correction_map.h');
  assert.match(map, new RegExp(`kMinMapPoints = ${MAP_POINTS.min}, kMaxMapPoints = ${MAP_POINTS.max};`));
  assert.match(map, new RegExp(`kMostStayMs = ${MOST_STAY_MS}`));
  assert.match(map, new RegExp(`stayMs = ${NEW_MAP.stayMs}`));
  assert.match(map, new RegExp(`warmFrom = ${NEW_MAP.warmFrom}`));
  assert.match(map, new RegExp(`kStoichPetrol = ${STOICH_PETROL}`));
  const colors = Object.fromEntries([...cpp('gauge_design.cpp').matchAll(/\{GaugeDesign::Map, LookRole::(\w+), "([^"]+)"\}/g)].map(([, r, c]) => [r.toLowerCase(), c]));
  assert.deepEqual(DESIGN_DEFAULTS.map.colors, colors);
});

test('what a new map has is what was asked for', () => {
  assert.equal(NEW_MAP.across.key, 'rpm');
  assert.equal(NEW_MAP.up.key, 'tps');
  assert.equal(NEW_MAP.across.points.length, 16);
  assert.equal(NEW_MAP.up.points.length, 16);
  assert.equal(NEW_MAP.trimForm, 'off');
  assert.deepEqual([NEW_MAP.cells, NEW_MAP.numbers, NEW_MAP.bigNumber, NEW_MAP.shows, NEW_MAP.stayMs, NEW_MAP.warm], [6, 'auto', true, 'factor', 500, true]);
  assert.deepEqual(MAP_CELLS, [2, 4, 6, 8, 10, 12, 14, 16]);
});

test('settings that make no sense become ones that do', () => {
  const o = mapOptions({ across: { key: 'rpm', points: [1, 2, 2, 3] }, up: [3], cells: 7, stayMs: -5, span: 900, low: 18, high: 10, targetAt: -1, shows: 'x', trimForm: {}, warm: 1, trim: 5 });
  assert.deepEqual(o.across.points, defaultPoints('rpm'));
  assert.equal(o.up.key, 'tps');
  assert.deepEqual([o.cells, o.stayMs, o.span, o.shows, o.trimForm, o.warm], [8, 0, 50, 'factor', 'off', true]);
  for (const k of ['low', 'high', 'targetAt', 'trim', 'goodAt']) assert.ok(!(k in o), k);
  assert.ok(!validPoints([1, 2, 3]) && !validPoints(Array.from({ length: 17 }, (_, i) => i)) && !validPoints([1, 2, NaN, 4]));
  assert.ok(validPoints([1, 2, 30, 31]));
});

test('points as far apart as round numbers allow', () => {
  assert.deepEqual(evenPoints(500, 8000, 16), defaultPoints('rpm'));
  assert.deepEqual(evenPoints(0, 100, 4), [0, 33, 67, 100]);
  assert.deepEqual(evenPoints(0.8, 1.1, 4), [0.8, 0.9, 1, 1.1]);
  for (const n of [4, 7, 16]) assert.ok(validPoints(evenPoints(-3, 1.5, n)));
});

test('an item on a page: its limits, its place, and the values it names', () => {
  const c = normalizeCustom({ mode: 'free', w: 466, h: 466, items: [item(), item({ cells: 2 }), item({ cells: 4 })] }, SCREEN);
  assert.equal(c.items.length, 2);
  assert.ok(isFull(c, { type: 'map' }) && !isFull(c, { type: 'graph' }));
  assert.equal(itemSummary({ items: [item(), { type: 'value', key: 'rpm' }] }), '1 value and 1 map');
  assert.deepEqual(keysOf(item({ trim: '5:Trim' })), ['rpm', 'tps', 'afr', 'afr_target', '5:Trim', 'clt']);
  assert.deepEqual(mapKeys(item({ trim: '5:Trim' })), ['rpm', 'tps', 'afr', 'afr_target', 'clt'], 'the lambda correction is off');
  assert.deepEqual(item(item()), item(), 'the same again');
  const place = { x: 2, y: 2, w: 462, h: 462 };
  const empty = { mode: 'easy', w: 466, h: 466, items: [] };
  assert.ok(fitsEasy(empty, -1, place, true, item()) && !fitsEasy(empty, -1, place, true, item({ wide: true })));
  assert.deepEqual(minSize('free', item({ wide: true })), MIN_WIDE_MAP);
  assert.ok(mapPanelPlace(76, 76, item(), 6, 6) && mapPanelPlace(100, 80, item({ wide: true }), 6, 6));
});

test('another view is the same map, other measures are another one', () => {
  const now = mapKey(item());
  for (const view of [{ cells: 16 }, { shows: 'measured' }, { numbers: 'off' }, { bigNumber: false }, { span: 5 }, { wide: true }, { look: { colors: { fill: '#123456' } } }, { stayMs: 1000 }, { warm: false }, { trim: '5:Trim' }]) {
    assert.equal(mapKey(item(view)), now, JSON.stringify(view));
  }
  const others = [{ across: { key: 'rpm', points: [1, 2, 3, 4] } }, { up: { key: 'map' } }, { measured: 'lambda' }, { target: '' }, { targetAt: 14.7 }, { trim: '5:Trim', trimForm: 'factor' }].map((o) => mapKey(item(o)));
  assert.equal(new Set([now, ...others]).size, others.length + 1);
  assert.match(mapId(now), /^[0-9a-f]{8}$/);
});

test('the dashboard keeps four that are different; the same on two pages is one', () => {
  const cfg = cfgOf(item(), item({ cells: 16 }), item({ up: { key: 'map' } }));
  assert.deepEqual(differentMaps(cfg).map((m) => m.pages), [[0, 1], [2]]);
  assert.ok(!tooManyMaps(cfg));
  for (const target of ['a', 'b', 'c']) cfg.pages.push(page(item({ target })));
  assert.ok(tooManyMaps(cfg));
  cfg.pages[0].layout = 'grid6';
  cfg.pages[1].layout = 'grid6';
  assert.ok(!tooManyMaps(cfg), 'a page that is not laid out by hand now has none');
});

test('which maps start again when settings are saved', () => {
  const before = cfgOf(item(), item({ up: { key: 'map' } }));
  const key = mapKey(item());
  assert.deepEqual(restartedMaps(before, structuredClone(before)), []);
  assert.deepEqual(restartedMaps(before, cfgOf(item({ cells: 2, shows: 'percent' }), item({ up: { key: 'map' } }))), [], 'another view');
  assert.deepEqual(restartedMaps(before, cfgOf(item({ across: { key: 'rpm', points: [1000, 2000, 3000, 4000] } }), item({ up: { key: 'map' } }))), [key]);
  assert.deepEqual(restartedMaps(before, cfgOf(item())), [], 'one that is taken off a page keeps its cells');
  assert.deepEqual(restartedMaps(before, cfgOf(item(), item({ up: { key: 'map' } }), item({ target: 'x' }))), [], 'one more');
});

test('a map of a difference starts again when that is one of two other values', () => {
  const cfg = (a, b, more = {}) => ({ ...cfgOf(item({ up: { key: 'diff1' } }), item()), differences: [{ id: 1, a, b, ...more }] });
  const before = cfg('map', 'baro');
  const [{ key }] = differentMaps(before);
  assert.deepEqual(restartedMaps(before, cfg('map', 'baro', { label: 'Boost' })), [], 'another name');
  assert.deepEqual(restartedMaps(before, cfg('clt', 'baro')), [key]);
  assert.deepEqual(restartedMaps(before, cfg('map', 'clt')), [key]);
  assert.deepEqual(restartedMaps(before, { ...before, differences: [] }), [], 'one that is gone: it can come back');
});

test('two items with the same map have the same rules; a new item starts as the map that is there', () => {
  const cfg = cfgOf(item({ low: 11 }), item({ low: 11 }), item({ target: 'x', low: 11 }));
  const [a, b, c] = cfg.pages.map((p) => p.custom.items[0]);
  Object.assign(a, { stayMs: 1500, warm: false, high: 17 });
  delete a.low;
  shareRules(cfg, a);
  assert.deepEqual([b.stayMs, b.warm, b.low, b.high], [1500, false, undefined, 17]);
  assert.deepEqual([c.stayMs, c.low], [500, 11], 'another map keeps its own');
  assert.equal(mapKey(firstMap(cfg, () => true)), mapKey(a));
  assert.equal(firstMap({ pages: [] }, () => true).measured, 'afr');
  const lambda = firstMap({ pages: [] }, (key) => key.startsWith('lambda'));
  assert.deepEqual([lambda.measured, lambda.target], ['lambda', 'lambda_target']);
});

test('a difference that is removed leaves a map without that value, and it says so', () => {
  const cfg = { ...cfgOf(item({ up: { key: 'diff1' }, trim: 'diff1', trimForm: 'percent0' }), item({ measured: 'diff2' })), differences: [{ id: 1, a: 'map', b: 'baro' }, { id: 2, a: 'afr', b: 'clt' }] };
  assert.ok(isUsed(cfg, 'diff1'));
  removeDifference(cfg, 'diff1');
  const [a, b] = cfg.pages.map((p) => p.custom.items[0]);
  assert.deepEqual([a.up.key, a.trim, a.trimForm, a.across.key], ['', undefined, 'percent0', 'rpm']);
  assert.equal(b.measured, 'diff2');
  assert.deepEqual(normalizeItem(a), a, 'also after it is saved: no other value comes in its place');
  const notes = mapNotes(a, (key) => ({ label: key, unit: '', available: true }));
  assert.ok(notes.some((n) => n.bad && n.text.includes('from the bottom to the top no value is chosen')));
  assert.ok(notes.some((n) => n.text.includes('no value is chosen for it')));
});

test('the values of a map are kept in the list that the dashboard decodes', () => {
  const cfg = cfgOf(item({ trim: '5:Trim', target: 'diff1', up: { key: 'g_lat' } }));
  assert.deepEqual(usedKeys(cfg).sort(), ['5:Trim', 'afr', 'clt', 'rpm']);
});

test('what keeps a map from working is said', () => {
  const units = { afr: 'AFR', lambda_target: 'λ', '5:Trim': '%', '5:Wideband': '' };
  const has = (...keys) => (key) => ({ label: key, unit: units[key] ?? '', available: keys.includes(key) });
  const say = (o, entryOf, more) => mapNotes(item(o), entryOf, more).map((n) => n.text).join('\n');
  assert.equal(say({}, has('rpm', 'tps', 'afr', 'afr_target', 'clt')), '');
  assert.match(say({}, has('rpm', 'tps', 'afr', 'clt')), /The correction shows "--".*"afr_target" is not in the CAN data.*works without it/);
  assert.match(say({}, has('tps', 'afr', 'afr_target', 'clt')), /Nothing is collected: from left to right "rpm"/);
  assert.match(say({ target: 'lambda_target' }, has('rpm', 'tps', 'afr', 'lambda_target', 'clt')), /converted: lambda 1 is AFR 14\.7/);
  assert.match(say({ measured: '5:Wideband' }, has('rpm', 'tps', '5:Wideband', 'afr_target', 'clt')), /does not say whether "5:Wideband" is AFR or lambda/);
  assert.match(say({ trim: '5:Trim' }, has('rpm', 'tps', 'afr', 'afr_target', 'clt', '5:Trim')), /"5:Trim" does not count while it is off/);
  assert.match(say({ trim: '5:Trim', trimForm: 'factor' }, has('rpm', 'tps', 'afr', 'afr_target', 'clt')), /shows "--": for the lambda correction "5:Trim"/);
  assert.match(say({}, has('rpm', 'tps', 'afr', 'afr_target')), /cold engine count too/);
  assert.match(say({}, has('rpm', 'tps', 'afr', 'afr_target', 'clt'), { odd: true }), /could not be right/);
  assert.equal(mixtureUnit('AFR'), 'afr');
});

test('a map from a log collects by the same rules', () => {
  const m = correctionMap(item({ stayMs: 200 }), { measured: 'afr', target: 'afr' });
  for (let ms = 0; ms <= 1000; ms += 50) m.step({ across: 3000, up: 20, measured: 15.435, target: 14.7, trim: null, warm: 85 }, ms);
  const filled = m.cells.filter((c) => c.count);
  assert.equal(filled.length, 1);
  assert.equal(filled[0].count, 9);
  assert.equal(filled[0].correction / filled[0].corrected, 10500);
  const w = mapWindow(16, 6);
  assert.ok(w.follow(9) && !w.follow(8) && !w.follow(6) && w.follow(5));
});

test('a text from a DBC does not become a formula in a spreadsheet', () => {
  for (const text of ['=1+1', '+A1', '-2', '@SUM(A1)', '  =x', '\t=x', '\r\n=x', '＝1']) assert.match(safeCell(text), /^'/, JSON.stringify(text));
  assert.equal(safeCell('Oil\tpump\n=1'), 'Oil pump =1');
  // Windows in Dutch and German separates on this one, also between quotes.
  assert.equal(safeCell('CLT;=1+1;x'), 'CLT,=1+1,x');
  assert.equal(safeCell(undefined), '');
  assert.equal(numberCell(1.05), '1.05');
  assert.equal(numberCell(1.05, 3), '1.050');
  assert.equal(numberCell(null), '');
});
