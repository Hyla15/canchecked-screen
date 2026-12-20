// The project's own EMU Black DBC (written from ECUMaster's EMU Black User Manual 1.4,
// chapter "CAN Stream"): frames filled in by hand from the table in the manual.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { parseDbc, decodeDbcBytes, toSignalsLayer } from '../../web/js/dbc/parser.js';
import { decodeSignal } from '../../web/js/dbc/decode.js';
import { root } from '../../tools/cli.mjs';

const dbc = parseDbc(decodeDbcBytes(readFileSync(join(root, 'test/fixtures/ECUMaster_EMU_Black_CAN_stream.dbc'))));
const emu = toSignalsLayer(dbc);

const FRAMES = {
  1536: ['AC 0D 64 FB B4 00 36 01', { RPM: 3500, TPS: 50, IAT: -5, MAP: 180, INJECTOR_PW: 310 * 0.016129 }],
  1537: ['00 02 00 04 00 01 FF 03', { AIN1: 2.5, AIN2: 5, AIN3: 1.25, AIN4: 1023 * 5 / 1024 }],
  1538: ['64 00 65 5F 48 30 F6 FF', { VSPD: 100, BARO: 101, OIL_TEMPERATURE: 95, OIL_PRESSURE: 4.5, FUEL_PRESSURE: 3, CLT: -10 }],
  1539: ['E7 3C 80 D2 34 03 20 03', { IGNITION_ANGLE: -12.5, DWELL_TIME: 3, LAMBDA: 1, LAMBDA_CORRECTION: 105, EGT1: 820, EGT2: 800 }],
  1540: ['03 28 F4 01 09 04 44 55', {
    GEAR: 3, ECU_TEMPERATURE: 40, BATTERY_VOLTAGE: 13.5, ERROR_FLAGS: 0x409, FLAGS1: 0x44, ETHANOL_CONTENT: 85,
  }],
  1541: ['50 52 F6 FF 0A 00 0F 14', {
    DBW_POSITION: 40, DBW_TARGET: 41, TC_DRPM_RAW: -10, TC_DRPM: 10, TC_TORQUE_REDUCTION: 15, PIT_LIMITER_TORQUE_REDUCTION: 20,
  }],
  1542: ['00 02 00 01 01 02 04 08', { AIN5: 2.5, AIN6: 1.25, OUTFLAGS1: 1, OUTFLAGS2: 2, OUTFLAGS3: 4, OUTFLAGS4: 8 }],
  // Byte 2 PWM#1, byte 3 DSG mode, byte 4 lambda target in hundredths: some files that go round have
  // these three wrong.
  1543: ['B4 00 28 05 5F 3C D2 04', { BOOST_TARGET: 180, PWM1_DC: 40, DSG_MODE: 5, LAMBDA_TARGET: 0.95, PWM2_DC: 60, FUEL_USED: 12.34 }],
};

test('the EMU DBC has the eight stream frames 0x600-0x607, little-endian', () => {
  assert.deepEqual(dbc.warnings, []);
  assert.deepEqual(emu.messages.map((m) => m.id), Object.keys(FRAMES).map(Number));
  for (const m of emu.messages) {
    assert.equal(m.dlc, 8);
    for (const s of m.signals) assert.equal(s.order, 'intel', s.name);
  }
});

test('every signal of the EMU DBC reads what the manual says', () => {
  for (const m of emu.messages) {
    const [hex, values] = FRAMES[m.id];
    const data = Uint8Array.from(hex.split(' '), (b) => parseInt(b, 16));
    assert.deepEqual(m.signals.map((s) => s.name), Object.keys(values));
    for (const s of m.signals) {
      const value = decodeSignal(data, 8, s);
      assert.ok(Math.abs(value - values[s.name]) < 1e-9, `${s.name}: ${value}, not ${values[s.name]}`);
    }
  }
});

test('the bits of the EMU flags have the names of the manual', () => {
  const bits = (id, name) => emu.messages.find((m) => m.id === id).signals.find((s) => s.name === name).bits;
  assert.match(bits(1540, 'ERROR_FLAGS')[0], /^ERR_CLT/);
  assert.match(bits(1540, 'ERROR_FLAGS')[10], /^ERR_FPR/);
  assert.match(bits(1540, 'FLAGS1')[0], /^GEARCUT/);
  assert.match(bits(1540, 'FLAGS1')[7], /^BRAKE SWITCH/);
  assert.equal(Object.keys(bits(1540, 'ERROR_FLAGS')).length, 11);
  assert.equal(Object.keys(bits(1540, 'FLAGS1')).length, 8);
  for (const name of ['OUTFLAGS1', 'OUTFLAGS2', 'OUTFLAGS3', 'OUTFLAGS4']) assert.ok(bits(1542, name)[0], name);
});
