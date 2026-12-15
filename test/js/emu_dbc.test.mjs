// The project's own EMU Black DBC (written from ECUMaster's EMU Black User Manual 1.4,
// chapter "CAN Stream") against the DBC from a user forum that the tests used before.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { parseDbc, decodeDbcBytes, toSignalsLayer } from '../../web/js/dbc/parser.js';
import { decodeSignal } from '../../web/js/dbc/decode.js';
import { root } from '../../tools/make_profile.mjs';

function load(file) {
  const dbc = parseDbc(decodeDbcBytes(readFileSync(join(root, 'test/fixtures', file))));
  assert.deepEqual(dbc.warnings, [], `${file} parses without warnings`);
  return toSignalsLayer(dbc);
}
const own = load('ECUMaster_EMU_Black_CAN_stream.dbc');
const forum = load('emu_black.dbc');

const signal = (layer, id, name) => {
  const m = layer.messages.find((x) => x.id === id);
  return m && m.signals.find((s) => s.name === name);
};

// Forum name -> own name, for the values both files carry at the same place.
const SAME = {
  1536: { RPM: 'RPM', TPS: 'TPS', IAT: 'IAT', MAP: 'MAP', INJPW: 'INJECTOR_PW' },
  1537: { AIN1: 'AIN1', AIN2: 'AIN2', AIN3: 'AIN3', AIN4: 'AIN4' },
  1538: { VSPD: 'VSPD', BARO: 'BARO', OILT: 'OIL_TEMPERATURE', OILP: 'OIL_PRESSURE', FUELP: 'FUEL_PRESSURE', CLT: 'CLT' },
  1539: { IGNANG: 'IGNITION_ANGLE', DWELL: 'DWELL_TIME', LAMBDA: 'LAMBDA', LAMCORR: 'LAMBDA_CORRECTION', EGT1: 'EGT1', EGT2: 'EGT2' },
  1540: { GEAR: 'GEAR', ECUTEMP: 'ECU_TEMPERATURE', BATT: 'BATTERY_VOLTAGE', ETHANOL_CONTENT: 'ETHANOL_CONTENT' },
  1541: {
    DBW_POS: 'DBW_POSITION', DBW_TRGT: 'DBW_TARGET', TC_DRPM_RAW: 'TC_DRPM_RAW', TC_DRPM: 'TC_DRPM',
    TC_TORQUE_REDUCTION: 'TC_TORQUE_REDUCTION', PIT_LIMIT_TORQUE_REDUCTION: 'PIT_LIMITER_TORQUE_REDUCTION',
  },
  1542: { AIN5: 'AIN5', AIN6: 'AIN6' },
  1543: { BOOST_TARGET: 'BOOST_TARGET', PWM2_DC: 'PWM2_DC', FUEL_USED: 'FUEL_USED' },
};

function randomFrames(count) {
  let seed = 12345;
  const next = () => (seed = (seed * 1103515245 + 12345) >>> 0) >>> 24;
  return Array.from({ length: count }, () => Uint8Array.from({ length: 8 }, next));
}

test('the own EMU DBC has the eight stream frames 0x600-0x607, little-endian', () => {
  assert.deepEqual(own.messages.map((m) => m.id), [1536, 1537, 1538, 1539, 1540, 1541, 1542, 1543]);
  for (const m of own.messages) {
    assert.equal(m.dlc, 8);
    for (const s of m.signals) assert.equal(s.order, 'intel', s.name);
  }
});

test('the own EMU DBC decodes what the forum DBC decodes, where both describe the same bytes', () => {
  const frames = randomFrames(200);
  for (const [id, pairs] of Object.entries(SAME)) {
    for (const [forumName, ownName] of Object.entries(pairs)) {
      const a = signal(forum, Number(id), forumName);
      const b = signal(own, Number(id), ownName);
      assert.ok(a && b, `${id} ${forumName} / ${ownName}`);
      for (const data of frames) {
        const va = decodeSignal(data, 8, a);
        const vb = decodeSignal(data, 8, b);
        // The forum file rounds 5/1024 and 1/128 to four significant digits.
        assert.ok(Math.abs(va - vb) <= Math.abs(vb) * 2e-4 + 1e-9, `${id} ${ownName}: ${va} vs ${vb}`);
      }
    }
  }
});

test('the forum DBC has frame 0x607 wrong; the own one follows the manual', () => {
  // Manual (and the EMUcan library): byte 2 PWM#1, byte 3 DSG mode, byte 4 lambda target / 100.
  const data = Uint8Array.from([0, 0, 40, 5, 95, 0, 0, 0]);
  assert.equal(decodeSignal(data, 8, signal(own, 1543, 'PWM1_DC')), 40);
  assert.equal(decodeSignal(data, 8, signal(own, 1543, 'DSG_MODE')), 5);
  assert.ok(Math.abs(decodeSignal(data, 8, signal(own, 1543, 'LAMBDA_TARGET')) - 0.95) < 1e-9);
  // The forum file reads lambda target from byte 3 with 1/128, and PWM#1 from byte 4.
  assert.notEqual(decodeSignal(data, 8, signal(forum, 1543, 'PWM1_DC')), 40);
  assert.ok(Math.abs(decodeSignal(data, 8, signal(forum, 1543, 'LAMBDA_TARGET')) - 0.95) > 0.5);
});

test('the bit masks of the own EMU DBC name the bits the forum DBC has as one-bit signals', () => {
  const masks = { 1540: ['ERROR_FLAGS', 'FLAGS1'], 1542: ['OUTFLAGS1', 'OUTFLAGS2', 'OUTFLAGS3', 'OUTFLAGS4'] };
  const key = (text) => text.toLowerCase().replace(/[^a-z0-9]/g, '');
  for (const [id, names] of Object.entries(masks)) {
    const ownMasks = names.map((n) => signal(own, Number(id), n));
    for (const s of forum.messages.find((m) => m.id === Number(id)).signals) {
      if (s.len !== 1) continue;
      const mask = ownMasks.find((m) => s.start >= m.start && s.start < m.start + m.len);
      const bit = s.start - mask.start;
      if (s.name === 'CRUISE_CTRL_ACTIVE') {
        // Not in the manual: bit 7 of OUTFLAGS4 stays unnamed.
        assert.equal(mask.bits[bit], undefined);
        continue;
      }
      assert.ok(mask.bits && mask.bits[bit], `${s.name}: ${mask.name} bit ${bit} has a name`);
      const ownKey = key(mask.bits[bit]);
      const forumKey = key(s.name).replace(/state$/, '').replace(/^paramout(\d)$/, 'po$1').replace(/^virtualout(\d)$/, 'vpo$1');
      assert.ok(ownKey.startsWith(forumKey) || ownKey.startsWith(forumKey.replace('limiter', 'limit')), `${s.name} = ${mask.bits[bit]}`);
    }
  }
});
