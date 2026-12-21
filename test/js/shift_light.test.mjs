// The shift lights (web/js/model/shift_light.js): the steps, colours and places of every shape and
// style, and display.json as the firmware reads and writes it. The recorded lights are what the
// firmware's test (test/test_shift_light) compares lib/dashcore with.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';

import { shiftLightTrace, traceText } from '../../tools/shift_light_trace.mjs';
import {
  RPM_DEFAULT, RPM_MAX, SHAPES, STYLES, lightStep, normalizeShiftLight, shiftLamps, stepColor, stepCount, stepRpm, stepSummary,
  storedShiftLight,
} from '../../web/js/model/shift_light.js';

const ROUND = { w: 466, h: 466, round: true };
const WIDE = { w: 480, h: 320, round: false };
const lampsOf = (shape, style, screen) => shiftLamps({ shape, style }, screen);
const disc = ({ x, y, r }) => ({ x, y, r });

test('steps and colours of the lights along the top', () => {
  const expected = [5200, 5416.667, 5633.333, 5850, 6066.667, 6283.333, 6500];
  expected.forEach((rpm, i) => assert.ok(Math.abs(stepRpm(6500, i + 1, 6) - rpm) < 0.01, `step ${i + 1}`));
  assert.deepEqual(Array.from({ length: 11 }, (_, i) => lightStep(i, 11)), [1, 2, 3, 4, 5, 6, 5, 4, 3, 2, 1]);
  const g = '#00FF00', o = '#FF8C00', r = '#FF0000';
  assert.deepEqual(lampsOf('top', 'dots', ROUND).map((l) => l.color), [g, g, g, o, o, r, o, o, g, g, g]);
  assert.deepEqual(stepSummary({ rpm: 6500 }), [
    { color: 'green', from: 5200 }, { color: 'orange', from: 5850 }, { color: 'red', from: 6283 }, { color: 'flash', from: 6500 },
  ]);
});

test('every shape starts at the same RPM, ends at the shift RPM and has the three colours', () => {
  for (const { value, count } of SHAPES) {
    const steps = stepCount(count);
    assert.equal(count % 2, 1, 'one light in the middle');
    assert.equal(stepRpm(6500, 1, steps), 5200);
    assert.equal(stepRpm(6500, steps + 1, steps), 6500);
    assert.equal(stepColor(1, steps), '#00FF00');
    assert.equal(stepColor(steps, steps), '#FF0000');
    const summary = stepSummary({ rpm: 6500, shape: value });
    assert.deepEqual(summary.map((s) => s.color), ['green', 'orange', 'red', 'flash']);
    // More lights: more steps in between, the colours at about the same RPM.
    [5200, 5850, 6283, 6500].forEach((rpm, i) => assert.ok(Math.abs(summary[i].from - rpm) < 60, `${value}: ${summary[i].from}`));
  }
});

test('dots along the top of the 466 px round screen, where they always were', () => {
  const d = lampsOf('top', 'dots', ROUND);
  assert.equal(d.length, 11);
  assert.deepEqual(disc(d[0]), { x: 95, y: 68, r: 12 });
  assert.deepEqual(disc(d[4]), { x: 203, y: 20, r: 12 });
  assert.deepEqual(disc(d[5]), { x: 233, y: 18, r: 12 });
  assert.equal(d[10].x, 371);
  d.forEach((dot, i) => {
    assert.equal(dot.x + d[10 - i].x, 466);
    assert.equal(dot.y, d[10 - i].y);
  });
});

test('dots in a row on a rectangular screen', () => {
  const d = lampsOf('top', 'dots', WIDE);
  assert.deepEqual(disc(d[5]), { x: 240, y: 14, r: 8 });
  assert.equal(d[6].x - d[5].x, 21);
  assert.ok(d.every((dot) => dot.y === 14));
});

test('the half ring goes from halfway over the top, the full ring all the way round', () => {
  for (const screen of [ROUND, WIDE]) {
    const half = lampsOf('half', 'dots', screen);
    assert.ok(half.every((l) => l.y <= screen.h / 2 + 1), 'nothing below the middle');
    assert.ok(Math.abs(half[0].y - screen.h / 2) < 30 && half[0].x < 30, 'from halfway up the left side');
    const ring = lampsOf('ring', 'dots', screen);
    assert.ok(ring.some((l) => l.y > screen.h - 30), 'also along the bottom');
    for (const dots of [half, ring]) {
      dots.forEach((dot, i) => {
        assert.ok(dot.x - dot.r >= 0 && dot.y - dot.r >= 0 && dot.x + dot.r <= screen.w && dot.y + dot.r <= screen.h);
        const next = dots[(i + 1) % dots.length];
        if (i + 1 < dots.length || dots === ring) assert.ok(Math.hypot(dot.x - next.x, dot.y - next.y) > 2 * dot.r, `${i} and the next one touch`);
      });
    }
  }
});

test('the solid band is closed: each piece begins where the one before it ends', () => {
  for (const { value, degrees } of SHAPES) {
    const arcs = lampsOf(value, 'solid', ROUND);
    assert.equal(arcs[0].from, -degrees / 2);
    assert.equal(arcs.at(-1).to, degrees / 2);
    arcs.slice(1).forEach((a, i) => assert.ok(Math.abs(a.from - arcs[i].to) < 1e-9));
    assert.ok(arcs.every((a) => a.outer === 233 && a.inner > 200));
  }
  // On a rectangular screen it is made of boxes along the edge: together the band, none twice.
  const boxes = lampsOf('ring', 'solid', WIDE);
  const band = boxes[0].h;
  const area = boxes.reduce((sum, b) => sum + b.w * b.h, 0);
  assert.ok(area >= 2 * (480 + 320 - 2 * band) * band, 'no holes');
  assert.ok(boxes.every((b) => b.x >= 0 && b.y >= 0 && b.x + b.w <= 480 && b.y + b.h <= 320));
});

test('display.json as the firmware reads it', () => {
  const plain = { shape: 'top', style: 'dots' };
  assert.deepEqual(normalizeShiftLight(undefined), { enabled: false, rpm: RPM_DEFAULT, ...plain });
  assert.deepEqual(normalizeShiftLight({ enabled: true, rpm: 7200 }), { enabled: true, rpm: 7200, ...plain });
  assert.deepEqual(normalizeShiftLight({ enabled: 1, rpm: 50000.4 }), { enabled: true, rpm: RPM_MAX, ...plain });
  assert.deepEqual(normalizeShiftLight({ enabled: 'yes', rpm: '7000' }), { enabled: false, rpm: RPM_DEFAULT, ...plain });
  assert.deepEqual(normalizeShiftLight({ enabled: false, rpm: 6999.6 }), { enabled: false, rpm: 7000, ...plain });
  assert.deepEqual(normalizeShiftLight({ rpm: 7000, shape: 'ring', style: 'solid' }), { enabled: false, rpm: 7000, shape: 'ring', style: 'solid' });
  assert.deepEqual(normalizeShiftLight({ rpm: 7000, shape: 'star', style: 3 }), { enabled: false, rpm: 7000, ...plain }, 'of newer firmware');
});

test('and as it writes it: what it always wrote, with the shape and the style when they are others', () => {
  assert.deepEqual(storedShiftLight({ enabled: true, rpm: 7200, ...{ shape: 'top', style: 'dots' } }), { enabled: true, rpm: 7200 });
  assert.deepEqual(storedShiftLight({ enabled: true, rpm: 7200, shape: 'half' }), { enabled: true, rpm: 7200, shape: 'half' });
  assert.deepEqual(storedShiftLight({ enabled: true, rpm: 7200, style: 'solid' }), { enabled: true, rpm: 7200, style: 'solid' });
  for (const shape of SHAPES) {
    for (const style of STYLES) {
      const cfg = { enabled: true, rpm: 6000, shape: shape.value, style: style.value };
      assert.deepEqual(normalizeShiftLight(storedShiftLight(cfg)), cfg);
    }
  }
});

test('the recorded lights for the firmware test are up to date (node tools/shift_light_trace.mjs)', () => {
  const recorded = readFileSync(new URL('../fixtures/shift_lights.json', import.meta.url), 'utf8').replaceAll('\r\n', '\n');
  assert.equal(recorded, traceText(shiftLightTrace()));
});
