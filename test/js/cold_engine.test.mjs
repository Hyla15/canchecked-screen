// What the shift lights do while the engine is cold (web/js/model/cold_engine.js): display.json as the
// firmware reads and writes it, and the values that say how warm it is. Engines that warm up and cool down are
// in test/fixtures/shift_lights.json, which the firmware's test follows too.

import assert from 'node:assert/strict';
import { test } from 'node:test';

import {
  COLD_DEFAULTS, ColdEngine, coldSample, coldShiftLight, normalizeColdEngine, storedColdEngine, temperatureChoices,
} from '../../web/js/model/cold_engine.js';

test('off by default, and then nothing is stored', () => {
  assert.deepEqual(normalizeColdEngine(undefined), COLD_DEFAULTS);
  assert.equal(COLD_DEFAULTS.enabled, false);
  for (const nothing of [undefined, null, {}, [], 'on', { enabled: false }]) assert.equal(storedColdEngine(nothing), undefined);
});

test('display.json as the firmware reads and writes it', () => {
  const set = { enabled: true, key: '768:Oil', below: 65.5, rpm: 3800, color: '#00A0FF' };
  assert.deepEqual(storedColdEngine({ ...set, color: '#00a0ff', extra: 1 }), set);
  assert.deepEqual(normalizeColdEngine({ enabled: 1, below: 'cold', rpm: 99999, color: 'blue' }), { ...COLD_DEFAULTS, enabled: true, rpm: 20000 });
  for (const off of [{ key: '' }, { key: 'no such value' }, { below: 1e30 }]) assert.equal(normalizeColdEngine({ enabled: true, ...off }).enabled, false);
  assert.deepEqual(storedColdEngine({ enabled: false, key: '' }), { ...COLD_DEFAULTS, key: '' }, 'it stays without a value');
});

test('never later than the usual lights', () => {
  assert.deepEqual(coldShiftLight({ enabled: true, rpm: 6500, shape: 'ring', style: 'solid' }, { enabled: true }), { enabled: true, rpm: 4000, shape: 'ring', style: 'solid' });
  assert.equal(coldShiftLight({ enabled: true, rpm: 3500 }, { enabled: true }).rpm, 3500);
  assert.equal(coldShiftLight({ enabled: false, rpm: 3500 }, { enabled: true }).rpm, 4000, 'those are off');
});

test('a sensor that hovers around the limit switches once', () => {
  const engine = new ColdEngine({ enabled: true });
  let switched = 0;
  let before = engine.update(60, 0);
  for (let ms = 100; ms < 120000; ms += 100) {
    const now = engine.update(70 + 2 * Math.sin(ms / 700) + (ms > 60000 ? 1 : 0), ms);
    switched += now !== before;
    before = now;
  }
  assert.equal(switched, 1);
  assert.equal(before, false);
});

test('what can say how warm the engine is: temperatures, with data first', () => {
  const values = [
    { key: 'rpm', label: 'RPM', unit: '', available: true }, { key: 'clt', label: 'CLT', unit: '°C', available: true },
    { key: '768:Gearbox', label: 'Gearbox', unit: 'degC', available: true }, { key: '768:Rail', label: 'Rail', unit: 'bar', available: true },
    { key: 'g_lat', label: 'G lat', unit: 'g', available: true },
  ];
  const cfg = { values: [{ key: 'iat' }, { key: 'oil_press' }], differences: [{ id: 2, a: 'clt', b: 'iat' }, { id: 3, a: 'afr', b: 'afr_target' }] };
  const choices = temperatureChoices(cfg, { values });
  assert.deepEqual(choices.map((c) => [c.key, c.available]), [['clt', true], ['768:Gearbox', true], ['oil_temp', false], ['iat', false], ['diff2', false]]);
  assert.deepEqual(temperatureChoices({ values: [] }, null).map((c) => c.key), ['oil_temp']);
});

test('the preview of Limit is well under the limit, in the unit it is shown in', () => {
  const sample = coldSample({ shiftLight: { enabled: false, rpm: 6500 } }, { label: 'Oil T', unit: '°F', shown: (c) => c * 1.8 + 32 });
  assert.deepEqual(sample, { rpm: 4000, line: 'Oil T 118 °F' });
});
