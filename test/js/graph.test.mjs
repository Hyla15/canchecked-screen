// The graphs in the browser (web/js/model/graph.js): the same as on the screen (dashcore/graph.h).

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { root } from '../../tools/cli.mjs';
import { MAX_OF, fitsEasy, isFull, itemSummary, minSize, normalizeCustom, normalizeItem } from '../../web/js/model/custom_layout.js';
import { DESIGN_DEFAULTS } from '../../web/js/model/gauge_design.js';
import { keysOf } from '../../web/js/model/gauge_values.js';
import { GRAPH, GRAPH_SECONDS, MIN_WIDE, graphOptions, graphPlace, graphSample, graphScale } from '../../web/js/model/graph.js';
import { removeDifference } from '../../web/js/model/own_values.js';

const SCREEN = { w: 466, h: 466 };
const cpp = (name) => readFileSync(join(root, 'lib/dashcore/src/dashcore', name), 'utf8');

test('the settings, their limits and the colours are those of the firmware', () => {
  const header = cpp('custom_layout.h');
  assert.match(header, new RegExp(`uint8_t seconds = ${GRAPH.seconds};`));
  assert.match(header, new RegExp(`kMinSeconds = ${GRAPH_SECONDS.min}, kMaxSeconds = ${GRAPH_SECONDS.max};`));
  assert.match(header, new RegExp(`kMinWideW = ${MIN_WIDE.w}, kMinWideH = ${MIN_WIDE.h};`));
  assert.match(header, new RegExp(`kMaxCustomGraphs = ${MAX_OF.graph};`));
  const colors = Object.fromEntries([...cpp('gauge_design.cpp').matchAll(/\{GaugeDesign::Graph, LookRole::(\w+), "([^"]+)"\}/g)].map(([, r, c]) => [r.toLowerCase(), c]));
  assert.deepEqual(DESIGN_DEFAULTS.graph.colors, colors);
});

test('a graph as the firmware stores it', () => {
  assert.deepEqual(normalizeItem({ type: 'graph', key: 'afr', x: 0, y: 0, w: 200, h: 200 }), { type: 'graph', key: 'afr', x: 0, y: 0, w: 200, h: 200, seconds: 30, wide: false });
  assert.deepEqual(graphOptions({ seconds: 3, wide: 1, min: 5, max: 5, helpAt: 14.7, helpKey: '' }), { seconds: 10, wide: false, helpAt: 14.7 });
  assert.deepEqual(graphOptions({ seconds: 61, wide: true, min: 5, helpKey: 'afr_tgt' }), { seconds: 60, wide: true, min: 5, helpKey: 'afr_tgt' });
  const own = normalizeItem({ type: 'graph', key: 'afr', w: 200, h: 200, look: { band: 'thick', needle: 'thick', colors: { fill: '#00ff00', major: '#878787' } } });
  assert.deepEqual(own.look, { band: 'thick', colors: { fill: '#00FF00' } });
});

test('a page has at most four, and none without a value', () => {
  const g = (key) => ({ type: 'graph', key, x: 0, y: 0, w: 200, h: 200 });
  const c = normalizeCustom({ mode: 'free', w: 466, h: 466, items: [g('a'), g(''), g('b'), g('c'), g('a'), g('d')] }, SCREEN);
  assert.deepEqual(c.items.map((it) => it.key), ['a', 'b', 'c', 'a']);
  assert.ok(isFull(c, { type: 'graph' }) && !isFull(c, { type: 'value' }));
  assert.equal(itemSummary({ items: [g('a'), { type: 'value', key: 'x' }] }), '1 value and 1 graph');
  assert.deepEqual(keysOf({ ...g('afr'), helpKey: 'afr_tgt' }), ['afr', 'afr_tgt']);
});

test('a round one is round, a rectangle is not', () => {
  const c = { mode: 'easy', w: 466, h: 466, items: [] };
  const place = { x: 2, y: 2, w: 462, h: 462 };
  assert.ok(fitsEasy(c, -1, place, true, { type: 'graph', key: 'afr', wide: false }));
  assert.ok(!fitsEasy(c, -1, place, true, { type: 'graph', key: 'afr', wide: true }));
  assert.deepEqual(minSize('free', { type: 'graph', wide: true }), MIN_WIDE);
  assert.equal(graphPlace(70, 70, { seconds: 30, wide: false }), null);
  assert.ok(graphPlace(76, 76, { seconds: 30, wide: false }) && graphPlace(90, 60, { seconds: 30, wide: true }));
});

test('a column takes at least two updates of the screen', () => {
  for (const seconds of [10, 25, 60]) {
    for (const w of [80, 200, 462]) {
      const g = graphPlace(w, w, { seconds, wide: false });
      assert.ok((seconds * 1000) / g.columns >= 66, `${w} pixels, ${seconds} s`);
    }
  }
});

test('the preview: on a scale of its own, or around the line', () => {
  const gauge = { min: 10, max: 20 };
  const auto = graphSample({ seconds: 30 }, gauge);
  assert.ok(Math.max(...auto.line) < 1 && Math.min(...auto.line) > 0);
  assert.ok(Math.max(...auto.line) - Math.min(...auto.line) > 0.5, 'it fills most of the height');
  assert.ok(Number.isNaN(auto.help));
  assert.ok(graphSample({ seconds: 30, helpAt: 19 }, gauge).help < 1, 'the dashed line is on it');
  assert.ok(graphSample({ seconds: 30, min: 0, max: 100, helpAt: 200 }, gauge).help > 1, 'or off a fixed one');
  const flat = graphScale(14.7, 14.7, 1);
  assert.ok(flat.max - flat.min >= 1);
});

test('the dashed line of a graph goes with the difference that it follows', () => {
  const cfg = {
    values: [{ key: 'diff1' }], differences: [{ id: 1, a: 'afr', b: 'afr_tgt' }],
    pages: [{ layout: 'custom', custom: { items: [{ type: 'graph', key: 'afr', helpKey: 'diff1' }, { type: 'graph', key: 'diff1' }] } }],
  };
  removeDifference(cfg, 'diff1');
  assert.deepEqual(cfg.pages[0].custom.items, [{ type: 'graph', key: 'afr' }]);
});
