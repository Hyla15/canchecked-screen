// CAN identifiers (web/js/dbc/can_id.js) and the sniffer's decoding of one frame
// (web/js/pages/can.js).
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

import { frameKey, idText, parseCanId } from '../../web/js/dbc/can_id.js';
import { decodeFrame, numText } from '../../web/js/pages/can.js';
import { hexToBytes } from '../../web/js/dbc/decode.js';
import { decodeFromFrame } from '../../web/js/profile/automap.js';

const signals = JSON.parse(readFileSync(new URL('../../profiles/me442/signals.json', import.meta.url), 'utf8'));
const message = (id) => signals.messages.find((m) => m.id === id);

// The same cases as on the dashboard (test/test_profile): the switch is compared with its bits, without sign, factor or offset.
test('the switch of a multiplexed signal', () => {
  const mux = { name: 'Mode', start: 0, len: 8, order: 'intel', signed: true, type: 'int', factor: 0.5, offset: 3, unit: '', mux: { role: 'multiplexor' } };
  const a = { name: 'A', start: 16, len: 8, order: 'intel', signed: false, type: 'int', factor: 1, offset: 0, unit: '', mux: { switch: 'Mode', value: 200 } };
  const m = { id: 5, name: 'Mx', dlc: 8, signals: [mux, a] };
  const shown = (hex) => decodeFrame(m, hexToBytes(hex), 4).find((r) => r.name === 'A')?.value;
  const mapped = (hex) => decodeFromFrame(m, a, { bytes: hexToBytes(hex), dlc: 4 });
  for (const read of [shown, mapped]) {
    assert.equal(read('C8 07 2A 00'), 42);
    assert.ok(read('07 C8 2A 00') == null);
  }
});

test('ID text', () => {
  assert.equal(idText(0x300, false), '0x300');
  assert.equal(idText(0x7, false), '0x007');
  assert.equal(idText(0x18FF50E5, true), '0x18FF50E5');
  assert.equal(idText(0x300, true), '0x00000300');
});

test('a standard and an extended ID with the same number have another key', () => {
  assert.equal(frameKey(0x300, false), '768');
  assert.equal(frameKey(0x300, true), 'x768');
});

test('CAN identifiers as typed', () => {
  assert.equal(parseCanId('0x360'), 0x360);
  assert.equal(parseCanId('360h'), 0x360);
  assert.equal(parseCanId(' 864 '), 864);
  assert.ok(Number.isNaN(parseCanId('0x')));
  assert.ok(Number.isNaN(parseCanId('12g')));
  assert.ok(Number.isNaN(parseCanId(null)));
});

test('numbers as the sniffer shows them', () => {
  assert.equal(numText(85.30000001), '85.3');
  assert.equal(numText(2000), '2000');
  assert.equal(numText(NaN), '--');
});

test('decodes ME1_1 and ME1_5 like the dashboard', () => {
  const rows = decodeFrame(message(0x300), hexToBytes('D0 07 00 00 00 00 00 00'), 8);
  assert.equal(rows.find((r) => r.name === 'RPM').value, 2000);
  const clt = decodeFrame(message(0x304), hexToBytes('00 00 00 00 97 FF 00 00'), 8).find((r) => r.name === 'CLT');
  assert.equal(numText(clt.value), '-10.5');
  assert.equal(clt.unit, 'deg C');
});

test('names the active bits of EPS_Ev_Msk', () => {
  const m = message(0x305);
  const sig = m.signals.find((s) => s.name === 'EPS_Ev_Msk');
  const bytes = new Uint8Array(8);
  const set = (raw) => {
    bytes.fill(0);
    for (let k = 0; k < sig.len; k++) {
      if ((raw >> k) & 1) bytes[(sig.start + k) >> 3] |= 1 << ((sig.start + k) & 7);
    }
  };
  set(0b0100010); // bits 1 and 5
  let row = decodeFrame(m, bytes, 8).find((r) => r.name === 'EPS_Ev_Msk');
  assert.equal(row.value, 34);
  assert.equal(row.text, 'Oil Pressure, Knock');
  set(0);
  row = decodeFrame(m, bytes, 8).find((r) => r.name === 'EPS_Ev_Msk');
  assert.equal(row.text, 'none');
});

test('a float that is not a number stays in the list, without a value', () => {
  const m = { signals: [{ name: 'F', start: 0, len: 32, order: 'intel', signed: false, type: 'float32', factor: 1, offset: 0, unit: 'bar' }] };
  const rows = decodeFrame(m, hexToBytes('00 00 C0 7F'), 4);
  assert.deepEqual(rows, [{ name: 'F', value: null, unit: 'bar', text: '' }]);
  assert.equal(numText(rows[0].value), '--');
});

test('skips signals that do not fit, and multiplexed signals of another mux value', () => {
  const m = {
    signals: [
      { name: 'Mux', start: 0, len: 8, order: 'intel', signed: false, factor: 1, offset: 0, mux: { role: 'multiplexor' } },
      { name: 'A', start: 8, len: 8, order: 'intel', signed: false, factor: 1, offset: 0, mux: { switch: 'Mux', value: 1 } },
      { name: 'B', start: 8, len: 8, order: 'intel', signed: false, factor: 1, offset: 0, mux: { switch: 'Mux', value: 2 } },
      { name: 'Far', start: 56, len: 8, order: 'intel', signed: false, factor: 1, offset: 0, mux: null, values: { 0: 'Off' } },
    ],
  };
  assert.deepEqual(decodeFrame(m, hexToBytes('02 2A'), 2).map((r) => r.name), ['Mux', 'B']);
  const full = decodeFrame(m, hexToBytes('01 2A 00 00 00 00 00 00'), 8);
  assert.deepEqual(full.map((r) => r.name), ['Mux', 'A', 'Far']);
  assert.equal(full[2].text, 'Off');
  // Value tables use the raw value: raw 2 with factor 0.5 and offset 10 is 11.
  const scaled = { signals: [{ name: 'S', start: 0, len: 8, order: 'intel', signed: false, factor: 0.5, offset: 10, mux: null, values: { 2: 'Two' } }] };
  const row = decodeFrame(scaled, hexToBytes('02'), 1)[0];
  assert.equal(row.value, 11);
  assert.equal(row.text, 'Two');
  assert.deepEqual(decodeFrame(null, new Uint8Array(8), 8), []);
});
