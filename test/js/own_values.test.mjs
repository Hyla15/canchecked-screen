// Values that do not come from the CAN bus (web/js/model/own_values.js): one value minus another, and
// the G-forces. The same examples as the dashboard's own tests (test/test_own_value):
// test/fixtures/own_values.json.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';

import { gaugeMiddle, gaugeScale } from '../../web/js/model/gauge.js';
import {
  MAX_DIFFERENCES, MOTION, addDifference, differenceChoices, firstDifference, isKey, isUsed, ownEntry, removeDifference, sameKind,
  setDifference, usedKeys,
} from '../../web/js/model/own_values.js';
import { addableValues, setAlert, setValueOverride, valueDisplay } from '../../web/js/model/screen.js';
import { shownUnit, unitKind } from '../../web/js/model/shown_unit.js';
import { channelById } from '../../web/js/profile/channels.js';
import { shownNumber } from '../../web/js/profile/units.js';

const examples = JSON.parse(readFileSync(new URL('../fixtures/own_values.json', import.meta.url), 'utf8'));

// The catalog entry of a key in the examples, as the dashboard gives it.
function entryOf(key) {
  const signal = examples.signals[key];
  if (signal) return { key, label: key.split(':')[1], ...signal, available: true, channel: false, gaugeMin: 0, gaugeMax: 100 };
  const { label, unit, decimals } = channelById(key);
  return { key, label, unit, decimals, available: true, channel: true };
}
const catalogOf = (...keys) => ({ values: [...new Set(keys)].map(entryOf) });
const close = (a, b) => Math.abs(a - b) < 1e-6;

test('a difference on the screen', () => {
  for (const o of examples.differences) {
    const cfg = { units: o.units, differences: [{ id: 1, a: o.of[0], b: o.of[1] }], values: [{ ...o.value, key: 'diff1' }] };
    const what = JSON.stringify(o);
    const cat = catalogOf(...o.of);
    const d = valueDisplay('diff1', cfg, cat);
    assert.deepEqual([d.label, d.unit, d.available], [o.label, o.unit, true], what);
    assert.equal(shownNumber(shownUnit('diff1', cfg), o.a - o.b).toFixed(d.decimals), o.text, what);
    const scale = gaugeScale('diff1', cfg, cat);
    assert.ok(close(scale.min, o.scale[0]) && close(scale.max, o.scale[1]), `${what}: ${scale.min} to ${scale.max}`);
  }
});

test('only values of the same kind', () => {
  for (const [a, b] of examples.notTheSameKind) {
    assert.equal(sameKind(entryOf(a), entryOf(b)), false, `${a} and ${b}`);
    assert.equal(ownEntry('diff1', { differences: [{ id: 1, a, b }] }, catalogOf(a, b)).available, false);
  }
  for (const { of: [a, b] } of examples.differences) assert.equal(sameKind(entryOf(a), entryOf(b)), true, `${a} and ${b}`);
});

test('the G-forces', () => {
  assert.deepEqual(MOTION.map((m) => m.key), examples.motion.map((o) => o.key));
  for (const { key, label, unit, decimals, scale } of examples.motion) {
    const e = ownEntry(key, {}, null);
    assert.deepEqual([e.label, e.unit, e.decimals, e.gaugeMin, e.gaugeMax, e.available], [label, unit, decimals, ...scale, true]);
    assert.deepEqual(gaugeScale(key, { values: [] }, null), { min: scale[0], max: scale[1] });
  }
  assert.deepEqual(['g_lat', 'g_long', 'g_total', 'diff3', 'afr', 'rpm'].map(gaugeMiddle), [0, 0, undefined, 0, 14.7, undefined]);
  const groups = (cfg) => addableValues(cfg, null, null).map((a) => a.key);
  assert.deepEqual(groups({ values: [{ key: 'g_lat' }] }), ['g_long', 'g_total']);
});

test('limits and gauge ends of a temperature difference: times 1.8, and never 32 more', () => {
  const cfg = { units: { temperature: 'degF' }, differences: [{ id: 1, a: 'oil_temp', b: 'clt' }], values: [{ key: 'diff1', alerts: [{ when: 'above', limit: 0 }] }] };
  assert.equal(unitKind('diff1', cfg).id, 'temperature');
  setAlert(cfg, 0, 0, 'limit', '36');
  setValueOverride(cfg, 0, 'gaugeMax', '90');
  assert.ok(close(cfg.values[0].alerts[0].limit, 20) && close(cfg.values[0].gaugeMax, 50));
  cfg.units = {};
  assert.equal(valueDisplay('diff1', cfg, catalogOf('oil_temp', 'clt')).unit, '°C');
});

test('what A and B can be', () => {
  const cat = catalogOf('rpm', 'afr', 'afr_target', 'clt', 'oil_temp', 'protection_flags', '768:Pump', '769:Rail');
  const cfg = { values: [{ key: 'map' }, { key: 'g_lat' }] };
  const keys = (list) => list.map((e) => e.key);
  // The RPM and the bit mask have nothing to go with; the MAP is not in this profile.
  assert.deepEqual(keys(differenceChoices(cfg, cat)), ['afr', 'afr_target', 'clt', 'oil_temp', '768:Pump', '769:Rail', 'map']);
  assert.deepEqual(keys(differenceChoices(cfg, cat, '768:Pump')), ['769:Rail', 'map']);
  assert.deepEqual(firstDifference(cfg, cat), { a: 'afr', b: 'afr_target' });
  assert.deepEqual(firstDifference(cfg, catalogOf('rpm', 'clt', 'oil_temp')), { a: 'clt', b: 'oil_temp' });
  assert.equal(firstDifference({ values: [] }, catalogOf('rpm')), null);
});

test('eight at most, and a number that is free is used again', () => {
  const cfg = { values: [], pages: [] };
  const pair = { a: 'afr', b: 'afr_target' };
  for (let id = 1; id <= MAX_DIFFERENCES; id++) assert.equal(addDifference(cfg, pair), `diff${id}`);
  assert.equal(addDifference(cfg, pair), null);
  assert.equal(firstDifference(cfg, catalogOf('afr', 'afr_target')), null);
  removeDifference(cfg, 'diff3');
  assert.equal(addDifference(cfg, pair), 'diff3');
});

test('another A takes a B that goes with it', () => {
  const cat = catalogOf('afr', 'afr_target', 'clt', 'iat', 'oil_temp');
  const cfg = { values: [], differences: [{ id: 1, a: 'afr', b: 'afr_target' }] };
  setDifference(cfg, cat, 'diff1', 'a', 'iat');
  assert.deepEqual(cfg.differences, [{ id: 1, a: 'iat', b: 'clt' }]);
  setDifference(cfg, cat, 'diff1', 'b', 'oil_temp');
  setDifference(cfg, cat, 'diff1', 'a', 'clt');
  assert.deepEqual(cfg.differences, [{ id: 1, a: 'clt', b: 'oil_temp' }]);
});

test('a cold engine that looks at one that is removed goes off, and not on with another value', () => {
  const cfg = {
    values: [{ key: 'diff1' }], pages: [], differences: [{ id: 1, a: 'oil_temp', b: 'iat' }, { id: 2, a: 'clt', b: 'iat' }],
    coldEngine: { enabled: true, key: 'diff2', below: 40, rpm: 3500, color: '#0000FF' },
  };
  removeDifference(cfg, 'diff1');
  assert.equal(cfg.coldEngine.enabled, true, 'it does not look at this one');
  removeDifference(cfg, 'diff2');
  assert.deepEqual(cfg.coldEngine, { enabled: false, key: '', below: 40, rpm: 3500, color: '#0000FF' });
});

test('the keys that the firmware knows', () => {
  for (const key of ['rpm', 'oil_temp', 'g_lat', 'diff1', 'diff8', '768:RPM', 'x419360254:Oil temp', '0:a']) assert.ok(isKey(key), key);
  for (const key of ['', 'diff9', 'diff0', 'nothing', '768:', ':RPM', '2048:RPM', 'x536870912:A', 'x:A', null, undefined, 5, {}, ['rpm'], ['diff1'], 'constructor']) assert.ok(!isKey(key), String(key));
});

test('one that is removed goes everywhere', () => {
  const cfg = {
    values: [{ key: 'rpm', alerts: [{ when: 'above', limit: 1, if: { key: 'diff1', when: 'above', limit: 2 } }] }, { key: 'diff1' }],
    differences: [{ id: 1, a: '768:Pump', b: '769:Rail' }],
    pages: [
      { layout: 'grid6', assign: ['rpm', 'diff1'], saved: { big1small4: { assign: ['diff1'] }, quad4: { assign: 'auto' } } },
      { layout: 'custom', assign: 'auto', custom: { items: [{ type: 'value', key: 'diff1' }, { type: 'value', key: 'rpm', parts: [{}, { key: 'diff1' }] }] } },
    ],
  };
  assert.deepEqual(usedKeys(cfg), ['rpm', 'diff1', '768:Pump', '769:Rail']);
  assert.equal(isUsed(cfg, 'diff1'), true);
  removeDifference(cfg, 'diff1');
  assert.equal(isUsed(cfg, 'diff1'), false);
  assert.equal(JSON.stringify(cfg).includes('diff'), false);
  assert.deepEqual(cfg.pages[0].assign, ['rpm', '']);
  assert.equal(cfg.pages[1].custom.items.length, 1);
  assert.equal(cfg.values[0].alerts.length, 1);
});
