import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { parseDbc, decodeDbcBytes, toSignalsLayer } from '../../web/js/dbc/parser.js';
import { decodeSignal } from '../../web/js/dbc/decode.js';
import { autoMap, looksLikeInput, isPlausible } from '../../web/js/profile/automap.js';
import { CHANNELS, CHANNEL_IDS, channelById, normalizeName } from '../../web/js/profile/channels.js';
import { commonWords, doubtfulMessage, nameWords, readName } from '../../web/js/profile/signal_names.js';
import { unitConversion, conversionFor } from '../../web/js/profile/units.js';
import { encodeSignal, bytesToHex } from '../../tools/can_encode.mjs';
import { ME442 } from '../../tools/profiles/me442.mjs';
import { root } from '../../tools/cli.mjs';

function load(file) {
  const dbc = parseDbc(decodeDbcBytes(readFileSync(join(root, 'test/fixtures', file))));
  assert.deepEqual(dbc.warnings, [], `${file} parses without warnings`);
  return toSignalsLayer(dbc);
}
const me14 = load('ME1_4.dbc');
const emu = load('ECUMaster_EMU_Black_CAN_stream.dbc');
const haltech = load('Haltech_Broadcast_V2.dbc');

const table = (result) => Object.fromEntries(Object.entries(result.channels).map(([ch, r]) => [ch, `${r.msg}:${r.signal}`]));

// One frame per message of a signals layer, with `values` ("Signal": physical value) and 0
// for the other signals. `skip`: message ids that are not on the bus.
function framesFor(layer, values = {}, skip = []) {
  const out = [];
  for (const m of layer.messages) {
    if (skip.includes(m.id)) continue;
    const bytes = new Uint8Array(m.dlc);
    for (const s of m.signals) {
      if (s.name in values) assert.ok(encodeSignal(bytes, s, values[s.name]), s.name);
    }
    out.push({ id: m.id, ext: !!m.ext, dlc: m.dlc, data: bytesToHex(bytes), n: 10 });
  }
  return out;
}

test('channels.js matches the channel table of the firmware', () => {
  const cpp = readFileSync(join(root, 'lib/dashcore/src/dashcore/channels.cpp'), 'utf8');
  const rows = [...cpp.matchAll(/\{Channel::\w+, "(\w+)", "([^"]*)", "([^"]*)", Quantity::(\w+), (\d+), (-?[\d.]+)f, (-?[\d.]+)f\}/g)];
  const quantity = { Speed: 'speed', Percent: 'percent', Pressure: 'pressure', Temperature: 'temperature', Afr: 'afr',
    Lambda: 'lambda', Voltage: 'voltage', Angle: 'angle', Count: 'count', VehicleSpeed: 'vehicleSpeed', Bitmask: 'bitmask' };
  assert.equal(rows.length, CHANNELS.length);
  rows.forEach((r, i) => {
    const c = CHANNELS[i];
    assert.equal(c.id, r[1], `channel ${i}`);
    assert.equal(c.label, r[2], c.id);
    assert.equal(c.unit, r[3], c.id);
    assert.equal(c.quantity, quantity[r[4]], c.id);
    assert.equal(c.decimals, Number(r[5]), c.id);
    assert.equal(c.min, Number(r[6]), c.id);
    assert.equal(c.max, Number(r[7]), c.id);
  });
  assert.equal(new Set(CHANNEL_IDS).size, CHANNEL_IDS.length);
});

test('aliases are normalized, unique per channel and never shared', () => {
  const owner = new Map();
  for (const c of CHANNELS) {
    assert.ok(c.aliases.length > 0, c.id);
    for (const a of [...c.aliases, ...(c.weak || []), ...Object.keys(c.ask || {})]) {
      assert.equal(normalizeName(a), a, `${c.id}: alias ${a} is not normalized`);
      assert.ok(!owner.has(a), `alias ${a} of ${c.id} is also an alias of ${owner.get(a)}`);
      owner.set(a, c.id);
    }
  }
  assert.equal(normalizeName('Oil_Pressure'), 'oilpressure');
  assert.equal(normalizeName(' Engine.Speed-1 '), 'enginespeed1');
  assert.equal(normalizeName('Öldruck'), 'oldruck');
});

test('the name of a signal: which channel, how sure, and what is in doubt', () => {
  assert.deepEqual(nameWords('ECU1_EngRPM_x'), ['ecu', '1', 'eng', 'rpm', 'x']);
  assert.deepEqual(nameWords('IATSensor kPa'), ['iat', 'sensor', 'kpa']);
  assert.deepEqual(nameWords(''), []);
  const read = (name, ...known) => readName(name, ...known).map((h) => [h.channel.id, h.tier, h.unit, h.doubt].join('|'));
  assert.deepEqual(read('Engine_Speed'), ['rpm|0||']);
  assert.deepEqual(read('ECU1_EngRPM_x'), ['rpm|1||']);
  assert.deepEqual(read('CLT_deg_F'), ['clt|0|degf|']);
  assert.deepEqual(read('EGT_1'), ['egt1|0||']);
  assert.deepEqual(read('Lambda1'), ['lambda|1||']);
  assert.deepEqual(read('Speed'), ['speed|2||']);
  assert.deepEqual(read('Lambda_Target'), ['lambda_target|0||'], 'not lambda');
  assert.deepEqual(read('EGT2'), ['egt1|0||By its name it is not the first EGT of the engine']);
  assert.deepEqual(read('Block_CLT'), ['clt|0||Its name says more than CLT: "block"']);
  assert.deepEqual(read('Timing'), ['ign_adv|2||Timing can be that of the ignition, or of the injection']);
  for (const other of ['RPM_Limit', 'Fan_RPM', 'CLT_Voltage', 'Soll_Motordrehzahl', 'Gearbox_Oil_Temp', 'TPS_MAP', 'Display_Speed', 'Pressure', '']) {
    assert.deepEqual(read(other), [], other);
  }
  // What all names start with tells nothing apart; the name of the message neither, except its number.
  assert.deepEqual([...commonWords(['MX5_2_RPM', 'MX5_2_CLT', 'MX5_2_Fan'])], ['mx', '5', '2']);
  assert.equal(commonWords(['MX5_RPM', 'MX5_CLT']).size, 0, 'two can be chance');
  assert.deepEqual(read('MX5_2_CLT', commonWords(['MX5_2_RPM', 'MX5_2_CLT', 'MX5_2_Fan'])), ['clt|0||']);
  assert.deepEqual(read('Block_CLT', new Set(), new Set(['block'])), ['clt|0||']);
  assert.match(read('EGT_2', new Set(), new Set(['2']))[0], /not the first/);
  assert.equal(doubtfulMessage(channelById('rpm'), 'Cooling_Fans'), true);
  assert.equal(doubtfulMessage(channelById('gear'), 'Gearbox'), false);
});

test('units: conversions to the channel unit', () => {
  const near = (a, b) => assert.ok(Math.abs(a - b) < 1e-6 * Math.max(1, Math.abs(b)), `${a} != ${b}`);
  const conv = (unit, ch, v) => {
    const c = conversionFor(unit, channelById(ch));
    return c ? v * c.scale + c.offset : v;
  };
  near(conv('K', 'clt', 373.15), 100);
  near(conv('degF', 'clt', 212), 100);
  near(conv('°F', 'iat', 32), 0);
  near(conv('psi', 'oil_press', 1), 6.894757293168);
  near(conv('Bar', 'fuel_press', 3.5), 350);
  near(conv('mph', 'speed', 100), 160.9344);
  near(conv('deg C', 'clt', 90), 90);
  assert.equal(conversionFor('deg C', channelById('clt')), null);
  assert.equal(conversionFor('kPa', channelById('map')), null);
  near(conv('lambda', 'afr', 1), 14.7);
  near(conv('AFR', 'lambda', 14.7), 1);
  assert.equal(unitConversion('kPa', 'temperature').ok, false);
  assert.equal(unitConversion('', 'temperature').note, 'unitless');
  assert.equal(unitConversion('furlongs', 'temperature').note, 'unknown');
  assert.equal(unitConversion('L', 'lambda').ok, true);  // EMU: "L" is lambda here
  assert.equal(unitConversion('ms', 'percent').ok, false);
  // MaxxECU: the quantity before the unit
  assert.equal(unitConversion('pressure:kPa', 'pressure').note, '');
  near(conv('pressure:psi', 'oil_press', 1), 6.894757293168);
  near(conv('temperature:F', 'clt', 212), 100);
  assert.equal(unitConversion('time:ms', 'percent').ok, false);
  assert.equal(unitConversion('afr:1', 'afr').note, '');  // a known unit with a ":" stays as it is
});

test('names that rusEFI, MaxxECU and Megasquirt DBCs use', () => {
  const sig = (name, start, unit, extra = {}) => ({
    name, start, len: 16, order: 'intel', signed: false, type: 'int', factor: 0.1, offset: 0, unit, min: null, max: null, ...extra,
  });
  const layer = {
    schema: 1,
    messages: [
      { id: 0x200, ext: false, name: 'Base', dlc: 8, signals: [
        sig('IntakeTemp', 0, 'deg C'), sig('FpLow', 16, 'kPa'), sig('VSS1', 32, 'm/s'), sig('adv_deg', 48, 'deg BTDC'),
      ] },
      { id: 0x201, ext: false, name: 'Status', dlc: 8, signals: [
        sig('Lambda_Average', 0, 'afr:LA', { factor: 0.001 }), sig('ECU_BatteryVoltage', 16, 'voltage:V'),
        sig('GearPosn', 32, ''), sig('ExhaustTemp1', 48, 'temperature:C'),
      ] },
      { id: 0x202, ext: false, name: 'More', dlc: 8, signals: [sig('afrtgt1', 0, 'AFR'), sig('fuel_press1', 16, 'kPa')] },
    ],
  };
  const r = autoMap(layer);
  assert.deepEqual(table(r), {
    iat: '512:IntakeTemp', fuel_press: '514:fuel_press1', speed: '512:VSS1', ign_adv: '512:adv_deg',
    lambda: '513:Lambda_Average', batt: '513:ECU_BatteryVoltage', gear: '513:GearPosn', egt1: '513:ExhaustTemp1',
    afr_target: '514:afrtgt1',
  });
  assert.deepEqual(r.channels.speed.convert, { from: 'm/s', to: 'km/h', scale: 3.6, offset: 0 });
  // rusEFI's "FpLow" only when no clearer name is there
  const fuel = (names) => autoMap({ schema: 1, messages: [{ id: 0x300, ext: false, name: 'Fuel', dlc: 8,
    signals: names.map((n, i) => sig(n, i * 16, 'kPa')) }] }).channels.fuel_press?.signal;
  assert.equal(fuel(['FpLow']), 'FpLow');
  assert.equal(fuel(['FpLow', 'Fuel_Pressure_1']), 'Fuel_Pressure_1');
});

test('ME1_4: automatic mapping equals the hand-made ME442 table', () => {
  const r = autoMap(me14);
  const expected = Object.fromEntries(Object.entries(ME442.channels).map(([ch, s]) => [ch, `${s.msg}:${s.signal}`]));
  assert.deepEqual(table(r), expected);
  for (const f of r.found) assert.equal(f.convert, null, f.channel);
  // Vehicle_Speed is in ME1_6 (773) and in the input message ME1_In_1 (832): the output wins.
  assert.equal(r.found.find((f) => f.channel === 'speed').alternatives, 1);
  assert.deepEqual(r.rejected, []);
  assert.equal(r.live, false);
});

// The EMU Black as its DBC names things is in profile.test.mjs; these are the short names and the
// units that others write for it.
test('short names, and a pressure in bar', () => {
  const sig = (name, start, unit, factor = 1, len = 8) => ({
    name, start, len, order: 'intel', signed: false, type: 'int', factor, offset: 0, unit, min: null, max: null,
  });
  const r = autoMap({
    schema: 1,
    messages: [
      { id: 0x602, ext: false, name: 'Liquids', dlc: 8, signals: [
        sig('VSPD', 0, 'km/h', 1, 16), sig('OILT', 24, 'C'), sig('OILP', 32, 'Bar', 0.0625), sig('FUELP', 40, 'Bar', 0.0625),
        sig('CLT', 48, 'C', 1, 16),
      ] },
      { id: 0x603, ext: false, name: 'Burning', dlc: 8, signals: [
        sig('IGNANG', 0, 'deg', 0.5), sig('LAMBDA', 16, 'L', 0.0078125), sig('LAMCORR', 24, '%', 0.5), sig('EGT1', 32, 'C', 1, 16),
      ] },
      { id: 0x604, ext: false, name: 'Rest', dlc: 8, signals: [sig('GEAR', 0, ''), sig('ECUTEMP', 8, 'C'), sig('BATT', 16, 'V', 0.027, 16)] },
    ],
  });
  assert.deepEqual(table(r), {
    clt: '1538:CLT', lambda: '1539:LAMBDA', batt: '1540:BATT', ign_adv: '1539:IGNANG', oil_press: '1538:OILP',
    oil_temp: '1538:OILT', fuel_press: '1538:FUELP', egt1: '1539:EGT1', gear: '1540:GEAR', speed: '1538:VSPD',
  });
  assert.deepEqual(r.channels.oil_press.convert, { from: 'Bar', to: 'kPa', scale: 100, offset: 0 });
  assert.deepEqual(r.channels.fuel_press.convert, { from: 'Bar', to: 'kPa', scale: 100, offset: 0 });
  assert.equal(r.channels.clt.convert, null);
  assert.ok(!('afr' in r.channels) && !('protection_flags' in r.channels));
});

test('Haltech broadcast: mapping of a big-endian DBC', () => {
  const r = autoMap(haltech);
  assert.deepEqual(table(r), {
    rpm: '864:RPM', tps: '864:Throttle_Position', map: '864:Manifold_Pressure', clt: '992:Coolant_Temperature',
    iat: '992:Air_Temperature', lambda: '1136:Wideband_Overall', lambda_target: '1001:Target_Lambda',
    batt: '882:Battery_Voltage', ign_adv: '866:Ignition_Angle', oil_press: '865:Oil_Pressure',
    oil_temp: '992:Oil_Temperature', fuel_press: '865:Fuel_Pressure', egt1: '883:EGT_1', gear: '1136:Gear',
    speed: '880:Vehicle_Speed',
  });
  for (const f of r.found) assert.equal(f.convert, null, f.channel);
});

test('live data decides between candidates and marks what is not received', () => {
  // ME1_6 (773) is not on the bus: speed comes from ME1_In_1 (832); gear and the flags
  // (only in 773) are not mapped but reported.
  const frames = framesFor(me14, { RPM: 3000, Vehicle_Speed: 50, CLT: 85 }, [773]);
  const r = autoMap(me14, { frames });
  assert.equal(r.live, true);
  assert.equal(table(r).speed, '832:Vehicle_Speed');
  assert.equal(r.found.find((f) => f.channel === 'speed').value, 50);
  assert.equal(r.found.find((f) => f.channel === 'rpm').plausible, true);
  assert.ok(!('gear' in r.channels));
  assert.deepEqual(r.notReceived.map((n) => n.channel).sort(), ['gear', 'protection_flags']);
  assert.equal(r.notReceived.find((n) => n.channel === 'gear').msg, 773);

  // Both on the bus, but 773 says 520 km/h and 832 says 60: the plausible one wins.
  const both = framesFor(me14, { Vehicle_Speed: 60 });
  const at773 = both.find((f) => f.id === 773);
  const sig773 = me14.messages.find((m) => m.id === 773).signals.find((s) => s.name === 'Vehicle_Speed');
  const bytes = Uint8Array.from(Buffer.from(at773.data, 'hex'));
  encodeSignal(bytes, sig773, 520);
  at773.data = bytesToHex(bytes);
  assert.equal(decodeSignal(bytes, bytes.length, sig773), 520);
  assert.equal(table(autoMap(me14, { frames: both })).speed, '832:Vehicle_Speed');
  // Without that, the output message wins again.
  assert.equal(table(autoMap(me14, { frames: framesFor(me14, { Vehicle_Speed: 60 }) })).speed, '773:Vehicle_Speed');
});

test('frames that were never counted do not count as live', () => {
  const frames = framesFor(me14).map((f) => ({ ...f, n: 0 }));
  const r = autoMap(me14, { frames });
  assert.equal(r.live, false);
  assert.equal(Object.keys(r.channels).length, 16);
});

test('a multiplexed signal counts only when its part of the message is sent', () => {
  const sig = (name, more) => ({ name, start: 8, len: 16, order: 'intel', signed: false, type: 'int', factor: 1, offset: 0, unit: '', min: null, max: null, ...more });
  const layer = (value) => ({
    schema: 1,
    messages: [{
      id: 5, ext: false, name: 'Muxed', dlc: 8,
      signals: [sig('Page', { start: 0, len: 8 }), sig('RPM', { mux: { switch: 'Page', value } }), sig('CLT', { mux: { switch: 'Gone', value: 1 } })],
    }],
  });
  const frames = [{ id: 5, ext: false, dlc: 8, n: 1, data: '01E8030000000000' }];
  const rpm = (value) => autoMap(layer(value), { frames }).found.find((f) => f.channel === 'rpm');
  assert.equal(rpm(1).value, 1000);
  assert.equal(rpm(2).value, null);
  assert.equal(autoMap(layer(1), { frames }).doubts.find((d) => d.channel === 'clt').candidates[0].value, null, 'its switch does not exist');
});

test('only: maps just the given channels', () => {
  const r = autoMap(haltech, { only: ['rpm', 'clt'] });
  assert.deepEqual(Object.keys(r.channels).sort(), ['clt', 'rpm']);
});

test('rejections: units, single bits, ranges and bit masks', () => {
  const layer = {
    schema: 1,
    messages: [{
      id: 0x100, ext: false, name: 'Engine', dlc: 8,
      signals: [
        { name: 'Coolant_Temp', start: 0, len: 8, order: 'intel', signed: false, type: 'int', factor: 1, offset: 0, unit: 'kPa', min: 0, max: 255 },
        { name: 'RPM', start: 8, len: 1, order: 'intel', signed: false, type: 'int', factor: 1, offset: 0, unit: '', min: 0, max: 1 },
        { name: 'Oil_Temp', start: 16, len: 8, order: 'intel', signed: false, type: 'int', factor: 1, offset: 1000, unit: 'C', min: 1000, max: 1255 },
        { name: 'IAT', start: 24, len: 8, order: 'intel', signed: false, type: 'int', factor: 1, offset: 233, unit: 'K', min: 233, max: 488 },
        { name: 'Protection_Flags', start: 32, len: 8, order: 'intel', signed: false, type: 'int', factor: 2, offset: 0, unit: '', min: 0, max: 255 },
      ],
    }],
  };
  const r = autoMap(layer);
  assert.deepEqual(table(r), { iat: '256:IAT' });
  assert.deepEqual(r.channels.iat.convert, { from: 'K', to: '°C', scale: 1, offset: -273.15 });
  const why = Object.fromEntries(r.rejected.map((x) => [x.channel, x.reason]));
  assert.match(why.clt, /unit "kPa" is not a temperature/);
  assert.match(why.rpm, /single bit/);
  assert.match(why.oil_temp, /range/);
  assert.match(why.protection_flags, /bit mask/);
});

test('input-like message names', () => {
  for (const n of ['ME1_In_1', 'ECU_Input', 'DashRequest', 'VehicleCmd', 'Rx_Data']) assert.ok(looksLikeInput(n), n);
  for (const n of ['ME1_6', 'Haltech_360', 'BaseID_2', 'Engine', 'Injection']) assert.ok(!looksLikeInput(n), n);
});

test('plausibility per channel', () => {
  assert.ok(isPlausible(channelById('clt'), 90));
  assert.ok(!isPlausible(channelById('clt'), 400));
  assert.ok(!isPlausible(channelById('rpm'), -5));
  assert.ok(isPlausible(channelById('protection_flags'), 12345));
});

test('the encoder is the exact reverse of the decoder', () => {
  const sigs = [
    { start: 0, len: 16, order: 'intel', signed: false, factor: 1, offset: 0 },
    { start: 7, len: 16, order: 'motorola', signed: true, factor: 0.1, offset: -40 },
    { start: 13, len: 11, order: 'intel', signed: true, factor: 0.5, offset: 0 },
    { start: 39, len: 12, order: 'motorola', signed: false, factor: 1, offset: 0 },
    { start: 32, len: 32, order: 'intel', signed: false, type: 'float32', factor: 1, offset: 0 },
  ];
  for (const s of sigs) {
    for (const v of [0, 1, -3, 100.5, 999]) {
      const bytes = new Uint8Array(8);
      assert.ok(encodeSignal(bytes, s, v));
      const lo = s.signed ? -(2 ** (s.len - 1)) : 0;
      const hi = s.signed ? 2 ** (s.len - 1) - 1 : 2 ** s.len - 1;
      const raw = Math.min(hi, Math.max(lo, Math.round((v - s.offset) / s.factor)));
      const expect = s.type === 'float32' ? Math.fround(v) : raw * s.factor + s.offset;
      assert.ok(Math.abs(decodeSignal(bytes, 8, s) - expect) < 1e-9, `${JSON.stringify(s)} ${v}`);
    }
  }
  assert.equal(encodeSignal(new Uint8Array(2), sigs[3], 1), false);
});

test('summary line', async () => {
  const { summarize } = await import('../../web/js/profile/automap.js');
  assert.equal(summarize(autoMap(me14)).headline, '16 channels mapped');
  const frames = framesFor(me14, { RPM: 3000, Vehicle_Speed: 50, CLT: 85, VBAT: 13.8 }, [773, 774]);
  const s = summarize(autoMap(me14, { frames }));
  assert.equal(s.headline, '13 channels mapped · 2 messages not received');
  assert.deepEqual(s.notReceivedMessages.sort(), ['773', '774']);
  const flat = summarize(autoMap(me14, { frames: framesFor(me14, { VBAT: 0 }) }));
  assert.equal(flat.headline, '16 channels mapped · 1 with an unlikely value');
  assert.deepEqual(flat.implausible, ['batt']);
});

test('CAN data of another ECU is not used to decide', () => {
  const r = autoMap(me14, { frames: framesFor(emu) });
  assert.equal(r.busMismatch, true);
  assert.equal(r.live, false);
  assert.equal(Object.keys(r.channels).length, 16);
  assert.deepEqual(r.notReceived, []);
  assert.equal(autoMap(me14, { frames: framesFor(me14) }).busMismatch, false);
  assert.equal(autoMap(me14).busMismatch, false);
});

test('summarize says why the names alone decided: no CAN data, or the CAN data of another ECU', async () => {
  const { summarize } = await import('../../web/js/profile/automap.js');
  assert.equal(summarize(autoMap(me14, { frames: framesFor(me14) })).namesOnly, '');
  assert.match(summarize(autoMap(me14)).namesOnly, /^There was no CAN data/);
  const other = [{ id: 0x600, ext: false, dlc: 8, data: '0000000000000000', n: 10 }];
  assert.match(summarize(autoMap(me14, { frames: other })).namesOnly, /none of it is a message of this DBC/);
});
