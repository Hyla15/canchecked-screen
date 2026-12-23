// The G-meter in the browser (web/js/model/g_meter.js): the same as on the screen (dashcore/g_meter.h).

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { root } from '../../tools/cli.mjs';
import { buildPanelTrace } from '../../tools/panel_trace.mjs';
import { fitsEasy, hasGMeter, isFull, itemSummary, normalizeCustom, normalizeItem } from '../../web/js/model/custom_layout.js';
import { G_METER, MAX_TRAIL, RANGE, ballPlace, gMeterOptions, gMeterSample } from '../../web/js/model/g_meter.js';
import { DESIGN_DEFAULTS } from '../../web/js/model/gauge_design.js';

const SCREEN = { w: 466, h: 466 };
const cpp = (name) => readFileSync(join(root, 'lib/dashcore/src/dashcore', name), 'utf8');

test('test/fixtures/panels.json is up to date (node tools/panel_trace.mjs)', () => {
  assert.deepEqual(JSON.parse(readFileSync(join(root, 'test/fixtures/panels.json'), 'utf8')), JSON.parse(JSON.stringify(buildPanelTrace())));
});

test('the settings, their limits and the colours are those of the firmware', () => {
  const header = cpp('custom_layout.h');
  assert.match(header, new RegExp(`float range = ${G_METER.range};`));
  assert.match(header, new RegExp(`uint8_t trail = ${G_METER.trail};`));
  assert.match(header, /bool flip = false;/);
  assert.match(header, /bool peaks = true;/);
  assert.match(header, new RegExp(`kMinRange = ${RANGE.min}f, kMaxRange = ${RANGE.max};`));
  assert.match(header, new RegExp(`kMaxTrail = ${MAX_TRAIL};`));
  const colors = Object.fromEntries([...cpp('gauge_design.cpp').matchAll(/\{GaugeDesign::GMeter, LookRole::(\w+), "([^"]+)"\}/g)].map(([, r, c]) => [r.toLowerCase(), c]));
  assert.deepEqual(DESIGN_DEFAULTS.gmeter.colors, colors);
});

test('the ball goes to where you are pushed, or the other way round', () => {
  const o = { ...G_METER, range: 1 };
  assert.ok(ballPlace(o, 0, -0.5).y < 0, 'braking: up');
  assert.ok(ballPlace(o, 0.5, 0).x < 0, 'a right-hand bend: to the left');
  assert.ok(ballPlace({ ...o, flip: true }, 0, -0.5).y > 0);
  assert.ok(ballPlace({ ...o, flip: true }, 0.5, 0).x > 0);
  const far = ballPlace(o, 3, 3);
  assert.ok(Math.abs(Math.hypot(far.x, far.y) - 54 * 1.1) < 1e-9, 'just outside the circle');
});

test('a G-meter as the firmware stores it', () => {
  assert.deepEqual(normalizeItem({ type: 'gmeter', x: 0, y: 0, w: 200, h: 200 }), { type: 'gmeter', x: 0, y: 0, w: 200, h: 200, ...G_METER });
  assert.deepEqual(gMeterOptions({ range: 9, trail: 4.6, flip: 1, peaks: false }), { range: 4, trail: 5, flip: false, peaks: false });
  assert.deepEqual(gMeterOptions({ range: 'x', trail: null }), G_METER);
  const own = normalizeItem({ type: 'gmeter', w: 200, h: 200, look: { colors: { needle: '#00ff00', fill: '#993C1D', track: '#123456' }, opacity: { face: 40 } } });
  assert.deepEqual(own.look, { colors: { needle: '#00FF00' }, opacity: { face: 40 } }, 'only what is different, and no design');
  assert.deepEqual(normalizeItem({ type: 'value', key: 'rpm', style: 'both', look: { design: 'gmeter' } }).look, { design: 'classic' }, 'no gauge can have its look');
});

test('a page has at most one, beside its twelve other items', () => {
  const values = Array.from({ length: 12 }, (_, i) => ({ type: 'value', key: `v${i}`, x: 0, y: 0, w: 60, h: 40 }));
  const meter = { type: 'gmeter', x: 0, y: 0, w: 200, h: 200 };
  const c = normalizeCustom({ mode: 'free', w: 466, h: 466, items: [...values, meter, meter, { type: 'value', key: 'x', w: 60, h: 40 }] }, SCREEN);
  assert.equal(c.items.length, 13);
  assert.ok(hasGMeter(c) && isFull(c, { type: 'gmeter' }) && isFull(c, { type: 'value' }) && !isFull(c, { type: 'line' }));
  assert.equal(itemSummary({ items: [meter] }), '0 values and the G-meter');
});

test('it is round: on a round screen it fits where a square does not', () => {
  const c = { mode: 'easy', w: 466, h: 466, items: [] };
  const place = { x: 2, y: 2, w: 462, h: 462 };
  assert.ok(fitsEasy(c, -1, place, true, { type: 'gmeter' }));
  assert.ok(!fitsEasy(c, -1, place, true, { type: 'value', key: 'rpm' }));
});

test('the sample of the preview goes with the settings', () => {
  assert.equal(gMeterSample({ ...G_METER, trail: 0 }).way.length, 1);
  assert.ok(gMeterSample({ ...G_METER, trail: 1 }).way.length < gMeterSample({ ...G_METER, trail: 6 }).way.length);
  const s = gMeterSample(G_METER);
  assert.ok(s.up > 0 && s.left > 0 && s.down > 0 && s.right > 0);
  assert.equal(gMeterSample({ ...G_METER, flip: true }).down, s.up);
  assert.equal(gMeterSample({ ...G_METER, range: 2 }).total, 2 * s.total);
});
