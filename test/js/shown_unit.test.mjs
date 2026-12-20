// The units a person can choose (web/js/profile/units.js, model/shown_unit.js): what a number,
// a gauge and an alert become in another unit. The same examples as the dashboard's own tests
// (test/test_shown_unit): test/fixtures/shown_units.json.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';

import { gaugeScale, gaugeZones } from '../../web/js/model/gauge.js';
import { alertSummary, setAlert, setAlertCondition, setValueOverride, valueDisplay } from '../../web/js/model/screen.js';
import { UNIT_KINDS, setUnitForAll, setUnitOf, shownUnit, unitForAll, unitKind } from '../../web/js/model/shown_unit.js';
import { SHOWN_UNITS, ownNumber, shownDecimals, shownNumber } from '../../web/js/profile/units.js';

const examples = JSON.parse(readFileSync(new URL('../fixtures/shown_units.json', import.meta.url), 'utf8'));
const unitOf = (id) => SHOWN_UNITS.find((u) => u.id === id);
const kind = (id) => UNIT_KINDS.find((k) => k.id === id);

test('numbers, and back as they were typed', () => {
  for (const { unit, own, shown } of examples.numbers) {
    assert.equal(shownNumber(unitOf(unit), Math.fround(own)), shown, `${own} in ${unit}`);
    const back = ownNumber(unitOf(unit), shown);
    assert.ok(Math.abs(back - own) < 1e-3, `${shown} ${unit} is ${back}`);
    assert.equal(shownNumber(unitOf(unit), Math.fround(back)), shown, `${shown} ${unit} typed`);
  }
  for (let f = -40; f <= 400; f += 0.5) assert.equal(shownNumber(unitOf('degF'), Math.fround(ownNumber(unitOf('degF'), f))), f);
  assert.equal(ownNumber(unitOf('degF'), 230), 110);
  assert.equal(shownNumber(null, 12.3456789), 12.3456789);
  assert.equal(shownNumber(unitOf('psi'), null), null);
  assert.equal(shownNumber(unitOf('psi'), undefined), undefined);
});

test('decimals', () => {
  for (const { channel, unit, decimals } of examples.decimals) assert.equal(shownDecimals(channel, unitOf(unit)), decimals, `${channel} in ${unit}`);
});

test('gauges get round ends', () => {
  for (const { channel, unit, min, max, shown } of examples.gauges) {
    const value = { key: channel, showIn: unit };
    if (min !== undefined) value.gaugeMin = Math.fround(min);
    if (max !== undefined) value.gaugeMax = Math.fround(max);
    const s = gaugeScale(channel, { values: [value] }, null);
    assert.ok(Math.abs(s.min - shown[0]) < 1e-4 && Math.abs(s.max - shown[1]) < 1e-4, `${channel} in ${unit}: ${s.min} to ${s.max}`);
  }
});

test('which unit a value gets', () => {
  const cfg = {
    units: { temperature: 'degF', pressure: 'bar' },
    values: [{ key: 'clt' }, { key: 'map', showIn: 'kPa' }, { key: 'oil_press', unit: 'psi' }, { key: 'fuel_press', showIn: 'psi', decimals: 1 }],
  };
  const of = (key) => shownUnit(key, cfg)?.id;
  assert.deepEqual(['clt', 'map', 'oil_press', 'fuel_press', 'iat', 'speed', 'rpm', '774:Knock'].map(of),
    ['degF', undefined, undefined, 'psi', 'degF', undefined, undefined, undefined]);
  const show = (key) => { const { unit, decimals } = valueDisplay(key, cfg, { values: [{ key, unit: 'own', decimals: 0 }] }); return `${decimals} ${unit}`; };
  assert.deepEqual(['clt', 'map', 'oil_press', 'fuel_press', 'speed'].map(show), ['0 °F', '0 own', '0 psi', '1 psi', '0 own']);
  assert.equal(shownUnit('clt', { units: { temperature: 'kelvin' } }), null, 'not one the dashboard knows');
  assert.equal(shownUnit('clt', null), null);
  assert.equal(unitKind('speed').id, 'speed');
  assert.equal(unitKind('batt'), undefined);
});

test('choosing a unit', () => {
  const cfg = { values: [{ key: 'map', unit: 'psi' }] };
  setUnitForAll(cfg, kind('pressure'), 'bar');
  setUnitForAll(cfg, kind('speed'), 'mph');
  assert.deepEqual(cfg.units, { pressure: 'bar', speed: 'mph' });
  assert.equal(unitForAll(cfg, kind('pressure')).text, 'bar');
  setUnitForAll(cfg, kind('pressure'), 'kPa');
  setUnitForAll(cfg, kind('speed'), 'km/h');
  assert.deepEqual(cfg, { values: [{ key: 'map', unit: 'psi' }] }, 'the own units: as it was');
  setUnitOf(cfg, 0, 'bar');
  assert.deepEqual(cfg.values[0], { key: 'map', showIn: 'bar' }, 'the text goes');
  setUnitOf(cfg, 0, '');
  assert.deepEqual(cfg.values[0], { key: 'map' });
  setUnitOf(cfg, 5, 'bar');
});

test('what is typed is kept in the own unit', () => {
  const cfg = { units: { temperature: 'degF', pressure: 'psi' }, values: [{ key: 'clt', alerts: [{ when: 'above', limit: 0 }] }, { key: 'oil_press' }] };
  const [clt, oil] = cfg.values;
  setAlert(cfg, 0, 0, 'limit', '230');
  assert.equal(clt.alerts[0].limit, 110);
  setAlertCondition(cfg, 0, 0, 'key', 'oil_press');
  setAlertCondition(cfg, 0, 0, 'limit', '30');
  assert.ok(Math.abs(clt.alerts[0].if.limit - 206.8427) < 1e-3);
  const summary = () => alertSummary(clt.alerts, (key) => key, (limit, key = 'clt') => shownNumber(shownUnit(key, cfg), limit));
  assert.equal(summary(), 'above 230 if oil_press above 30');
  assert.equal(gaugeZones(clt.alerts, gaugeScale('clt', cfg, null), shownUnit('clt', cfg))[0].from, (230 - 100) / 160);
  setValueOverride(cfg, 1, 'gaugeMax', '174');
  assert.ok(Math.abs(oil.gaugeMax - 1199.6878) < 1e-3);
  assert.deepEqual(gaugeScale('oil_press', cfg, null), { min: 0, max: 174 });

  delete cfg.units;  // the same alert and gauge, in °C and kPa
  assert.equal(summary(), 'above 110 if oil_press above 206.842719');
  assert.equal(gaugeZones(clt.alerts, gaugeScale('clt', cfg, null))[0].from, 70 / 80);
});
