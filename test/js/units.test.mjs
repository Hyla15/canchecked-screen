// The units in DBC files: every way people write them, and what a pressure counts from.

import { test } from 'node:test';
import assert from 'node:assert/strict';

import { channelById } from '../../web/js/profile/channels.js';
import { conversionFor, otherZero, unitConversion, unitKey } from '../../web/js/profile/units.js';

const shown = (value, unit, channel) => {
  const c = conversionFor(unit, channelById(channel));
  return Number((c ? value * c.scale + c.offset : value).toFixed(2));
};

test('one unit, written in many ways', () => {
  for (const [channel, value, out, spellings] of [
    ['clt', 90, 90, ['°C', 'C', 'deg C', 'Deg. C', 'degC', 'Grad C', 'Celsius', '[°C]', '(C)', 'Â°C', '?C', '\uFFFDC', 'temperature:C', 'º C']],
    ['clt', 212, 100, ['°F', 'F', 'deg F', 'Fahrenheit', 'Â°F']],
    ['clt', 373.15, 100, ['K', 'Kelvin', '°K']],
    ['map', 100, 100, ['kPa', 'KPA', 'kPa abs', 'kPa(a)', 'kPaA', 'pressure:kPa']],
    ['map', 1, 100, ['bar', 'Bar', 'bar abs']],
    ['map', 1013, 101.3, ['mbar', 'hPa']],
    ['speed', 100, 160.93, ['mph', 'mi/h', 'MPH']],
    ['speed', 100, 100, ['km/h', 'kph', 'kmh', 'Km/H']],
    ['rpm', 3000, 3000, ['rpm', '1/min', 'U/min', 'tr/min', 'min^-1', 'r.p.m.']],
    ['rpm', 3, 3000, ['krpm']],
    ['batt', 13800, 13.8, ['mV']],
    ['ign_adv', 12, 12, ['deg', '°', '°BTDC', 'deg BTDC', '°KW', 'dBTDC']],
  ]) {
    for (const s of spellings) {
      const { ok, note } = unitConversion(s, channelById(channel).quantity);
      assert.ok(ok && note !== 'unknown' && note !== 'unitless', `${channel}: "${s}" is known`);
      assert.equal(shown(value, s, channel), out, `${channel}: ${value} ${s}`);
    }
  }
});

test('what says nothing, too little, or something else', () => {
  for (const none of ['', ' ', '-', 'none', 'N/A', '1', null, undefined]) {
    assert.equal(unitKey(none), '');
    assert.equal(unitConversion(none, 'pressure').note, 'unitless');
  }
  for (const vague of ['deg', '°', 'counts', 'raw', 'x10', '0.1 C']) {
    const c = unitConversion(vague, 'temperature');
    assert.deepEqual([c.ok, c.note], [true, 'unknown'], vague);
  }
  assert.equal(unitConversion('kPa', 'temperature').ok, false);
  assert.equal(unitConversion('V', 'pressure').ok, false);
  assert.equal(unitConversion('rpm/s', 'speed').ok, false);
});

test('a pressure that counts from the outside air becomes one from vacuum, and the other way round', () => {
  assert.equal(shown(0, 'kPa(g)', 'map'), 101.33);
  assert.equal(shown(14.7, 'psig', 'map'), 202.68);
  assert.equal(shown(4, 'bar abs', 'oil_press'), 298.68);
  assert.equal(shown(4, 'bar', 'oil_press'), 400, 'without a mark it is as the channel has it');
  assert.equal(shown(4, 'barg', 'oil_press'), 400);
  const zero = (unit, id) => otherZero(unitConversion(unit, 'pressure'), channelById(id));
  assert.deepEqual([zero('psig', 'map'), zero('psia', 'map'), zero('psi', 'map'), zero('bara', 'oil_press')], [true, false, false, true]);
});
