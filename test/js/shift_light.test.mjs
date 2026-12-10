// The shift lights (web/js/model/shift_light.js): the same steps, colours and dot positions
// as the firmware (test/test_shift_light), and display.json as the firmware reads it.

import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  DOTS, RPM_DEFAULT, RPM_MAX, dotColor, dotStep, normalizeShiftLight, shiftLightDots, stepRpm, stepSummary,
} from '../../web/js/model/shift_light.js';

test('steps and colours', () => {
  const expected = [5200, 5416.667, 5633.333, 5850, 6066.667, 6283.333, 6500];
  expected.forEach((rpm, i) => assert.ok(Math.abs(stepRpm(6500, i + 1) - rpm) < 0.01, `step ${i + 1}`));
  assert.deepEqual(Array.from({ length: DOTS }, (_, i) => dotStep(i)), [1, 2, 3, 4, 5, 6, 5, 4, 3, 2, 1]);
  const g = '#00FF00', o = '#FF8C00', r = '#FF0000';
  assert.deepEqual(Array.from({ length: DOTS }, (_, i) => dotColor(i)), [g, g, g, o, o, r, o, o, g, g, g]);
  assert.deepEqual(stepSummary(6500), [
    { color: 'green', from: 5200 }, { color: 'orange', from: 5850 }, { color: 'red', from: 6283 }, { color: 'flash', from: 6500 },
  ]);
});

test('dots on the 466 px round screen, as the firmware places them', () => {
  const d = shiftLightDots({ w: 466, h: 466, round: true });
  assert.equal(d.length, DOTS);
  assert.deepEqual(d[0], { x: 95, y: 68, r: 12 });
  assert.deepEqual(d[4], { x: 203, y: 20, r: 12 });
  assert.deepEqual(d[5], { x: 233, y: 18, r: 12 });
  assert.equal(d[10].x, 371);
  d.forEach((dot, i) => {
    assert.equal(dot.x + d[DOTS - 1 - i].x, 466);
    assert.equal(dot.y, d[DOTS - 1 - i].y);
  });
});

test('dots in a row on a rectangular screen', () => {
  const d = shiftLightDots({ w: 480, h: 320, round: false });
  assert.deepEqual(d[5], { x: 240, y: 14, r: 8 });
  assert.equal(d[6].x - d[5].x, 21);
  assert.ok(d.every((dot) => dot.y === 14));
});

test('display.json as the firmware reads it', () => {
  assert.deepEqual(normalizeShiftLight(undefined), { enabled: false, rpm: RPM_DEFAULT });
  assert.deepEqual(normalizeShiftLight({ enabled: true, rpm: 7200 }), { enabled: true, rpm: 7200 });
  assert.deepEqual(normalizeShiftLight({ enabled: 1, rpm: 50000.4 }), { enabled: true, rpm: RPM_MAX });
  assert.deepEqual(normalizeShiftLight({ enabled: 'yes', rpm: '7000' }), { enabled: false, rpm: RPM_DEFAULT });
  assert.deepEqual(normalizeShiftLight({ enabled: false, rpm: 6999.6 }), { enabled: false, rpm: 7000 });
});
