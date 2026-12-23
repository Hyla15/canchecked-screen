import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { parseDbc, decodeDbcBytes, toSignalsLayer } from '../../web/js/dbc/parser.js';
import { autoMap } from '../../web/js/profile/automap.js';
import {
  buildMapping, updateMapping, effectiveSignal, setChannel, setOverrideField, overrideOf, checkManual,
  putManual, removeManual, normalizeMapping, mappedChannels, followUnit, chooseCandidate, withCorrections,
} from '../../web/js/profile/mapping.js';
import { root } from '../../tools/cli.mjs';

const me14Text = decodeDbcBytes(readFileSync(join(root, 'test/fixtures/ME1_4.dbc')));
const layerOf = (text) => toSignalsLayer(parseDbc(text));
const me14 = layerOf(me14Text);
const autoMapping = (layer) => buildMapping(layer, autoMap(layer).channels, { auto: true });

// Another version of the ME1_4 template: EGT_1 moved to another message (ME1_7), CLT with
// another factor, Fuel_Press gone.
function variant() {
  let t = me14Text;
  const egt = ' SG_ EGT_1 : 0|16@1+ (0.1,0) [0|0] "deg C" Vector__XXX';
  assert.ok(t.includes(egt));
  t = t.replace(`${egt}\n`, '').replace(`${egt}\r\n`, '');
  t = t.replace(' SG_ Fuel_Press : 24|8@1+ (5,0) [0|0] "kPa" Vector__XXX', ' SG_ EGT_1 : 24|8@1+ (5,0) [0|0] "deg C" Vector__XXX');
  t = t.replace(' SG_ CLT : 32|16@1- (0.1,0) [0|0] "deg C"', ' SG_ CLT : 32|16@1- (0.01,0) [0|0] "deg C"');
  return layerOf(t);
}

test('re-upload of the same DBC changes nothing', () => {
  const m = autoMapping(me14);
  const { mapping, changes } = updateMapping(m, me14, { oldSignals: me14 });
  assert.deepEqual(changes, []);
  assert.deepEqual(mapping.channels, m.channels);
  assert.deepEqual(mapping.snapshot, m.snapshot);
});

test('re-upload: moved, changed and missing signals are reported', () => {
  const old = autoMapping(me14);
  setChannel(old, me14, 'oil_press', { msg: 772, signal: 'Oil_P' });  // chosen by hand: auto false
  setOverrideField(old, { msg: 772, signal: 'CLT' }, 'factor', 0.1);
  setOverrideField(old, { msg: 774, signal: 'Fuel_Press' }, 'offset', -100);
  const next = variant();
  const { mapping, changes } = updateMapping(old, next, { oldSignals: me14, screenKeys: ['774:Fuel_Press', '768:RPM'] });
  const kinds = changes.map((c) => `${c.kind}:${c.channel ?? ''}`);

  // EGT_1 follows its name to ME1_7.
  assert.deepEqual(mapping.channels.egt1, { msg: 774, ext: false, signal: 'EGT_1', auto: true, convert: null });
  assert.equal(mapping.snapshot.egt1.start, 24);
  assert.ok(kinds.includes('moved:egt1'));
  // CLT is still there, with another factor: kept, reported, and the correction is flagged.
  assert.equal(mapping.channels.clt.signal, 'CLT');
  const clt = changes.find((c) => c.kind === 'changed' && c.channel === 'clt');
  assert.match(clt.text, /factor 0\.1 → 0\.01/);
  assert.equal(mapping.snapshot.clt.factor, 0.01);
  assert.ok(changes.some((c) => c.kind === 'override-changed' && /CLT/.test(c.text)));
  // Fuel_Press is gone: the automatic mapping is redone (nothing found), its correction stays.
  assert.equal(mapping.channels.fuel_press, undefined);
  assert.ok(kinds.includes('unmapped:fuel_press'));
  assert.ok(changes.some((c) => c.kind === 'override-missing' && /Fuel_Press/.test(c.text)));
  assert.ok(overrideOf(mapping, { msg: 774, signal: 'Fuel_Press' }));
  assert.ok(changes.some((c) => c.kind === 'screen-missing' && /Fuel_Press/.test(c.text)));
  assert.ok(!changes.some((c) => /RPM/.test(c.text)));
  // Oil pressure was chosen by hand and is unchanged.
  assert.equal(mapping.channels.oil_press.auto, false);
});

test('re-upload: what the new DBC leaves in doubt is not mapped, and can be chosen', () => {
  const old = autoMapping(me14);
  const next = layerOf(me14Text
    // CLT without a scale and with a unit that says nothing, a second oil pressure instead of the first, EGT_1 in a message of limits
    .replace(' SG_ CLT : 32|16@1- (0.1,0) [0|0] "deg C"', ' SG_ CLT : 32|16@1- (1,0) [0|0] "counts"')
    .replace(' SG_ Oil_P : ', ' SG_ Oil_P_2 : ')
    .replace(' SG_ EGT_1 : 0|16@1+ (0.1,0) [0|0] "deg C" Vector__XXX', '')
    .replace('BO_ 768 ', 'BO_ 1000 Limits: 8 X\n SG_ EGT_1 : 0|16@1+ (0.1,0) [0|0] "deg C" X\n\nBO_ 768 '));
  const { mapping, changes, doubts } = updateMapping(old, next, { oldSignals: me14 });
  const text = (ch) => changes.find((c) => c.channel === ch)?.text;
  for (const ch of ['clt', 'oil_press', 'egt1']) {
    assert.equal(mapping.channels[ch], undefined, ch);
    assert.equal(mapping.snapshot[ch], undefined, ch);
    assert.ok(doubts.some((d) => d.channel === ch), ch);
  }
  assert.equal(text('clt'), 'CLT: the unit of its signal CLT is another one. Which one it is now is not certain: choose it yourself.');
  assert.match(text('oil_press'), /^Oil P: its signal is gone\. Which one/);
  assert.match(text('egt1'), /^EGT: its signal EGT_1 moved to Limits\. Which one/);
  assert.equal(mapping.channels.rpm.signal, 'RPM');
  // By hand, a signal is followed wherever it goes.
  const own = autoMapping(me14);
  setChannel(own, me14, 'egt1', { msg: 775, signal: 'EGT_1' });
  assert.equal(updateMapping(own, next, { oldSignals: me14 }).mapping.channels.egt1.msg, 1000);
});

test('a candidate that was chosen: by hand, with the unit as a correction', () => {
  const layer = layerOf('BO_ 1 A: 8 X\n SG_ CLT : 0|16@1- (0.1,0) [0|0] "" X\n SG_ MAP : 16|16@1- (0.1,0) [0|0] "psig" X\n');
  const { doubts, channels } = autoMap(layer);
  assert.deepEqual(channels, {});
  const m = buildMapping(layer, channels, { auto: true });
  const [map, clt] = ['map', 'clt'].map((ch) => doubts.find((d) => d.channel === ch));
  assert.deepEqual(clt.candidates[0].units, ['°C', '°F', 'K']);
  chooseCandidate(m, layer, clt, clt.candidates[0], '°F');
  assert.deepEqual(m.channels.clt, { msg: 1, ext: false, signal: 'CLT', auto: false, convert: { from: '°F', to: '°C', scale: 0.555555556, offset: -17.7777778 } });
  assert.deepEqual(m.overrides, [{ msg: 1, ext: false, signal: 'CLT', set: { unit: '°F' } }]);
  // With the correction in it, nothing is left to ask: mapped again, it is the same signal.
  assert.deepEqual(autoMap(withCorrections(layer, m), { only: ['clt'] }).channels.clt.convert, m.channels.clt.convert);
  assert.equal(withCorrections(layer, null), layer);

  // The outside air is added; the unit is the one of the DBC, so there is nothing to correct.
  chooseCandidate(m, layer, map, map.candidates[0], 'psig');
  assert.deepEqual(m.channels.map.convert, { from: 'psig', to: 'kPa', scale: 6.89475729, offset: 101.325 });
  assert.equal(m.overrides.length, 1);
  chooseCandidate(m, layer, map, null);
  assert.equal(m.channels.map, null, 'none of them: switched off');
  // Another choice undoes the first one.
  chooseCandidate(m, layer, clt, clt.candidates[0], 'K');
  assert.equal(m.channels.clt.convert.from, 'K');
  chooseCandidate(m, layer, clt, null);
  assert.deepEqual([m.channels.clt, m.overrides], [null, []]);
});

test('re-upload: a signal chosen by hand that is gone stays, and is reported', () => {
  const old = autoMapping(me14);
  setChannel(old, me14, 'fuel_press', { msg: 774, signal: 'Fuel_Press' }, { auto: false });
  const { mapping, changes } = updateMapping(old, variant(), { oldSignals: me14 });
  assert.equal(mapping.channels.fuel_press.signal, 'Fuel_Press');
  assert.ok(changes.some((c) => c.kind === 'missing' && c.channel === 'fuel_press'));
});

test('re-upload: channels switched off stay off, free channels are mapped', () => {
  const old = autoMapping(me14);
  setChannel(old, me14, 'afr', null);
  delete old.channels.gear;
  const { mapping, changes } = updateMapping(old, me14);
  assert.equal(mapping.channels.afr, null);
  assert.equal(mapping.channels.gear.signal, 'Gear_Pos');
  assert.ok(changes.some((c) => c.kind === 'new' && c.channel === 'gear'));
  assert.ok(!mappedChannels(mapping).includes('afr'));
});

test('re-upload: a new unit changes the conversion of an automatic mapping', () => {
  const old = autoMapping(me14);
  const next = layerOf(me14Text.replace(' SG_ Oil_P : 16|16@1- (0.1,0) [0|0] "kPa"', ' SG_ Oil_P : 16|16@1- (0.001,0) [0|0] "bar"'));
  const { mapping, changes } = updateMapping(old, next, { oldSignals: me14 });
  assert.deepEqual(mapping.channels.oil_press.convert, { from: 'bar', to: 'kPa', scale: 100, offset: 0 });
  assert.match(changes.find((c) => c.channel === 'oil_press').text, /converted from bar/);
});

test('re-upload: another unit also counts for a signal that was chosen by hand', () => {
  const file = (id, sig) => layerOf(`BO_ 768 A: 8 X\n SG_ RPM : 0|16@1+ (1,0) [0|8000] "rpm" X\n\nBO_ ${id} B: 8 X\n SG_ ${sig} X\n`);
  // What the dashboard shows for a signal of `value` in the DBC's unit.
  const shown = (m, value) => (m.convert ? value * m.convert.scale + (m.convert.offset || 0) : value);
  for (const [ch, name, before, after, value, expected] of [
    ['oil_press', 'Oil_P', '(0.01,0) [0|10] "bar"', '(1,0) [0|1000] "kPa"', 400, 400],
    ['oil_press', 'Oil_P', '(1,0) [0|1000] "kPa"', '(0.01,0) [0|10] "bar"', 4, 400],
    ['clt', 'CLT', '(0.5,0) [0|300] "degF"', '(0.25,0) [0|150] "degC"', 100, 100],
  ]) {
    for (const id of [769, 770]) {  // in the same message, and moved to another one
      const v1 = file(769, `${name} : 0|16@1+ ${before}`);
      const old = buildMapping(v1, autoMap(v1).channels);  // by hand
      assert.equal(old.channels[ch].auto, false);
      const v2 = file(id, `${name} : 0|16@1+ ${after}`);
      const now = updateMapping(old, v2, { oldSignals: v1 }).mapping.channels[ch];
      assert.equal(now.msg, id);
      assert.ok(Math.abs(shown(now, value) - expected) < 0.01, `${ch}, ${before} to ${after}: ${shown(now, value)}`);

      // A conversion that was typed was for the old unit too; it stays while the unit means the same.
      const typed = { from: 'x', to: 'y', scale: 7, offset: 1 };
      old.channels[ch].convert = typed;
      assert.deepEqual(updateMapping(old, v2, { oldSignals: v1 }).mapping.channels[ch].convert, now.convert);
      const same = file(id, `${name} : 0|16@1+ ${before.replace('(', '(2')}`);
      assert.deepEqual(updateMapping(old, same, { oldSignals: v1 }).mapping.channels[ch].convert, typed);

      // A unit that does not go with it: rather no value than a wrong one.
      const r = updateMapping(old, file(id, `${name} : 0|16@1+ (1,0) [0|5] "V"`), { oldSignals: v1 });
      assert.equal(r.mapping.channels[ch], undefined);
      assert.match(r.changes.find((c) => c.channel === ch).text, /in another unit now, which does not go with it/);
    }
  }
});

test('a damaged mapping: entries that name no signal are left out', () => {
  const good = { msg: 5, ext: false, signal: 'A' };
  const m = normalizeMapping({
    channels: { rpm: good, clt: {}, iat: { msg: 5 }, map: 'text', tps: { signal: 'A' }, afr: null },
    overrides: [null, { msg: 5, signal: '' }, { ...good, set: { factor: 2 } }], manual: 'none', snapshot: {},
  });
  assert.deepEqual(m.channels, { rpm: good, afr: null });
  assert.deepEqual(m.overrides, [{ ...good, set: { factor: 2 } }]);
  assert.deepEqual(m.manual, []);
});

test('corrections: fields, message move and reset', () => {
  const m = autoMapping(me14);
  const ref = { msg: 772, ext: false, signal: 'CLT' };
  assert.equal(effectiveSignal(me14, m, ref).overridden, false);
  setOverrideField(m, ref, 'factor', 0.2);
  setOverrideField(m, ref, 'msg', 0x123);
  setOverrideField(m, ref, 'ext', false);
  let e = effectiveSignal(me14, m, ref);
  assert.equal(e.sig.factor, 0.2);
  assert.equal(e.msg, 0x123);
  assert.equal(e.sig.start, 32);
  assert.equal(e.overridden, true);
  setOverrideField(m, ref, 'msg', undefined);  // also drops ext
  assert.deepEqual(overrideOf(m, ref).set, { factor: 0.2 });
  setOverrideField(m, ref, 'factor', undefined);
  assert.equal(overrideOf(m, ref), null);
  e = effectiveSignal(me14, m, ref);
  assert.equal(e.sig.factor, 0.1);
  assert.equal(e.msg, 772);
  assert.throws(() => setOverrideField(m, ref, 'name', 'X'));
  setOverrideField(m, ref, 'factor', undefined);  // nothing to take back
  assert.deepEqual(m.overrides, []);
});

test('manual signals: check, add, rename, map and remove', () => {
  const m = normalizeMapping(null);
  const s = { msg: 0x5f0, ext: false, signal: 'Boost', dlc: 8, def: { start: 0, len: 16, order: 'intel', signed: false, type: 'int', factor: 0.1, offset: 0, unit: 'kPa' } };
  assert.equal(checkManual(s, me14, m), '');
  assert.match(checkManual({ ...s, msg: 0x800 }, me14, m), /0x7FF/);
  assert.match(checkManual({ ...s, signal: 'bad name' }, me14, m), /name/);
  assert.match(checkManual({ ...s, def: { ...s.def, len: 0 } }, me14, m), /length/);
  assert.match(checkManual({ ...s, msg: 768, signal: 'RPM' }, me14, m), /already has a signal RPM in the DBC/);
  putManual(m, s);
  assert.match(checkManual(s, me14, m), /your own signals/);
  assert.equal(checkManual(s, me14, m, s), '');  // editing itself
  setChannel(m, me14, 'map', s);
  assert.deepEqual(m.channels.map, { msg: 0x5f0, ext: false, signal: 'Boost', auto: false, convert: null });
  assert.equal(m.snapshot.map, undefined);
  const e = effectiveSignal(me14, m, s);
  assert.equal(e.source, 'manual');
  assert.equal(e.sig.factor, 0.1);

  putManual(m, { ...s, signal: 'Boost2' }, s);
  assert.equal(m.channels.map.signal, 'Boost2');
  assert.equal(m.manual.length, 1);
  removeManual(m, { ...s, signal: 'Boost2' });
  assert.equal(m.channels.map, null);
  assert.equal(m.manual.length, 0);
});

test('a manual signal is not touched by a new DBC', () => {
  const m = autoMapping(me14);
  putManual(m, { msg: 0x5f0, ext: false, signal: 'Boost', dlc: 8, def: { start: 0, len: 16, unit: 'kPa' } });
  setChannel(m, me14, 'map', { msg: 0x5f0, signal: 'Boost' });
  const { mapping, changes } = updateMapping(m, me14, { oldSignals: me14 });
  assert.equal(mapping.channels.map.signal, 'Boost');
  assert.deepEqual(changes, []);
});

test('effective layer: corrections, moves and own signals', async () => {
  const { effectiveLayer } = await import('../../web/js/profile/mapping.js');
  const m = autoMapping(me14);
  setOverrideField(m, { msg: 772, signal: 'CLT' }, 'factor', 0.2);
  setOverrideField(m, { msg: 772, signal: 'Oil_T' }, 'msg', 0x600);
  putManual(m, { msg: 0x5f0, ext: false, signal: 'Boost', dlc: 2, def: { start: 0, len: 16, unit: 'kPa' } });
  putManual(m, { msg: 768, ext: false, signal: 'Extra', dlc: 8, def: { start: 56, len: 8 } });
  const layer = effectiveLayer(me14, m);
  const msg = (id) => layer.messages.find((x) => x.id === id);
  const clt = msg(772).signals.find((s) => s.name === 'CLT');
  assert.equal(clt.factor, 0.2);
  assert.equal(clt.corrected, true);
  assert.ok(!msg(772).signals.some((s) => s.name === 'Oil_T'));
  const oil = msg(0x600).signals[0];
  assert.deepEqual(oil.ref, { msg: 772, ext: false, signal: 'Oil_T' });
  assert.equal(msg(0x5f0).dlc, 2);
  assert.equal(msg(0x5f0).signals[0].origin, 'manual');
  assert.equal(msg(768).signals.at(-1).name, 'Extra');
  assert.equal(msg(768).name, 'ME1_1');
  assert.deepEqual(layer.messages.map((x) => x.id), [...layer.messages.map((x) => x.id)].sort((a, b) => a - b));
  // Without a mapping it is the DBC as it is, plus refs.
  const plain = effectiveLayer(me14, null);
  assert.equal(plain.messages.length, me14.messages.length);
  assert.equal(plain.messages[0].signals.length, me14.messages[0].signals.length);
});

test('a corrected unit changes the conversion of the channels that show the signal', () => {
  const m = autoMapping(me14);
  const ref = { msg: 772, ext: false, signal: 'CLT' };
  setOverrideField(m, ref, 'unit', 'degF');
  assert.deepEqual(followUnit(m, me14, ref), ['clt']);
  assert.equal(m.channels.clt.convert.from, 'degF');
  assert.ok(Math.abs(212 * m.channels.clt.convert.scale + m.channels.clt.convert.offset - 100) < 1e-6);
  assert.deepEqual(followUnit(m, me14, ref), []);
  setOverrideField(m, ref, 'unit', undefined);
  assert.deepEqual(followUnit(m, me14, ref), ['clt']);
  assert.equal(m.channels.clt.convert, null);
});

test('a corrected unit keeps its conversion, however the channel is mapped again', () => {
  const ref = { msg: 772, ext: false, signal: 'CLT' };
  for (const dbcUnit of ['', 'deg C']) {
    const layer = layerOf(me14Text.replace(' SG_ CLT : 32|16@1- (0.1,0) [0|0] "deg C"', ` SG_ CLT : 32|16@1- (0.1,0) [0|0] "${dbcUnit}"`));
    const m = autoMapping(layer);
    setOverrideField(m, ref, 'unit', '°F');
    followUnit(m, layer, ref);
    const fahrenheit = m.channels.clt.convert;
    assert.equal(Math.round(194 * fahrenheit.scale + fahrenheit.offset), 90);

    // The signal chosen again by hand, chosen automatically, and all channels mapped again.
    setChannel(m, layer, 'clt', ref);
    assert.deepEqual(m.channels.clt, { ...ref, auto: false, convert: fahrenheit });
    setChannel(m, layer, 'clt', autoMap(layer, { only: ['clt'] }).found[0], { auto: true });
    assert.deepEqual(m.channels.clt, { ...ref, auto: true, convert: fahrenheit });
    const again = buildMapping(layer, autoMap(layer).channels, { auto: true, base: { ...m, channels: {}, snapshot: {} } });
    assert.deepEqual(again.channels.clt, { ...ref, auto: true, convert: fahrenheit });
    assert.equal(again.snapshot.clt.unit, dbcUnit, 'what the DBC says, to see later whether it changed');

    // A new DBC with another unit: the correction still decides.
    const next = layerOf(me14Text.replace(' SG_ CLT : 32|16@1- (0.1,0) [0|0] "deg C"', ' SG_ CLT : 32|16@1- (0.1,0) [0|0] "K"'));
    const { mapping, changes } = updateMapping(m, next, { oldSignals: layer });
    assert.ok(changes.some((c) => c.kind === 'changed' && c.channel === 'clt'));
    assert.deepEqual(mapping.channels.clt.convert, fahrenheit);
  }
  // By hand, its own conversion stays.
  const m = autoMapping(me14);
  setOverrideField(m, ref, 'unit', '°F');
  setChannel(m, me14, 'clt', ref, { convert: null });
  assert.equal(m.channels.clt.convert, null);
});

test('re-upload: a fitting signal in a message that is not on the bus is named', () => {
  const old = autoMapping(me14);
  const next = layerOf(me14Text.replace(' SG_ Fuel_Press : 24|8@1+', ' SG_ Fuel_Pressure : 24|8@1+'));
  const frames = me14.messages.filter((m) => m.id !== 774).map((m) => ({ id: m.id, ext: false, dlc: m.dlc, data: '00'.repeat(m.dlc), n: 5 }));
  const { mapping, changes } = updateMapping(old, next, { oldSignals: me14, frames });
  assert.equal(mapping.channels.fuel_press, undefined);
  assert.match(changes.find((c) => c.channel === 'fuel_press').text, /Fuel_Pressure in ME1_7 would fit, but that message is not on the bus/);
  // Without CAN data it is mapped.
  assert.equal(updateMapping(old, next, { oldSignals: me14 }).mapping.channels.fuel_press.signal, 'Fuel_Pressure');
});
