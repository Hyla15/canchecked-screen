import { test } from 'node:test';
import assert from 'node:assert/strict';
import { decodeSignal, extractBits, hexToBytes } from '../../web/js/dbc/decode.js';

const intel = (start, len, extra = {}) => ({ start, len, order: 'intel', signed: false, factor: 1, offset: 0, ...extra });
const moto = (start, len, extra = {}) => ({ start, len, order: 'motorola', signed: false, factor: 1, offset: 0, ...extra });
const close = (actual, expected, eps = 1e-9) =>
  assert.ok(Math.abs(actual - expected) < eps, `${actual} != ${expected}`);

test('ME442 values (same cases as the C++ decoder tests)', () => {
  assert.equal(decodeSignal(hexToBytes('D0 07 00 00 00 00 00 00'), 8, intel(0, 16)), 2000);
  close(decodeSignal(hexToBytes('00 00 00 00 55 03 00 00'), 8, intel(32, 16, { signed: true, factor: 0.1 })), 85.3);
  close(decodeSignal(hexToBytes('00 00 00 00 97 FF 00 00'), 8, intel(32, 16, { signed: true, factor: 0.1 })), -10.5);
  close(decodeSignal(hexToBytes('00 00 00 00 00 00 96 00'), 8, intel(48, 8, { factor: 0.05, offset: 7.5 })), 15.0);
  assert.equal(decodeSignal(hexToBytes('00 00 00 00 00 00 00 AA'), 8, intel(56, 8, { factor: 0.5 })), 85);
});

test('Intel: non-aligned, single bit, signed', () => {
  const d = hexToBytes('F0 0F 00 00 00 00 00 00');
  assert.equal(extractBits(d, 8, intel(4, 8)), 0xffn);
  assert.equal(decodeSignal(hexToBytes('08'), 1, intel(3, 1)), 1);
  assert.equal(decodeSignal(hexToBytes('08'), 1, intel(2, 1)), 0);
  assert.equal(decodeSignal(hexToBytes('0E'), 1, intel(0, 4, { signed: true })), -2);
});

test('Intel: full 64 bits', () => {
  const d = hexToBytes('01 23 45 67 89 AB CD EF');
  assert.equal(extractBits(d, 8, intel(0, 64)), 0xefcdab8967452301n);
});

test('Motorola (DBC sawtooth numbering)', () => {
  // Start bit is the MSB. 16 bits starting at bit 7 = byte 0 high, byte 1 low.
  assert.equal(decodeSignal(hexToBytes('12 34'), 2, moto(7, 16)), 0x1234);
  // 12 bits from bit 3: low nibble of byte 0, then byte 1.
  assert.equal(decodeSignal(hexToBytes('AB CD'), 2, moto(3, 12)), 0xbcd);
  // Signed 16-bit starting at bit 23 (byte 2 high): 0xFF9C = -100.
  assert.equal(decodeSignal(hexToBytes('00 00 FF 9C'), 4, moto(23, 16, { signed: true })), -100);
  // Inside one byte: bits 5..3 of 0b00101000 = 0b101.
  assert.equal(decodeSignal(hexToBytes('28'), 1, moto(5, 3)), 5);
});

test('float32 and float64', () => {
  const f32 = new DataView(new ArrayBuffer(4));
  f32.setFloat32(0, 13.25, true); // Intel = little-endian
  const d32 = new Uint8Array(f32.buffer);
  assert.equal(decodeSignal(d32, 4, intel(0, 32, { type: 'float32', signed: true })), 13.25);

  const f64 = new DataView(new ArrayBuffer(8));
  f64.setFloat64(0, -1234.5678, true);
  const d64 = new Uint8Array(f64.buffer);
  assert.equal(decodeSignal(d64, 8, intel(0, 64, { type: 'float64' })), -1234.5678);

  // Motorola float32: big-endian bytes, start bit 7.
  const be = new DataView(new ArrayBuffer(4));
  be.setFloat32(0, -0.5, false);
  assert.equal(decodeSignal(new Uint8Array(be.buffer), 4, moto(7, 32, { type: 'float32' })), -0.5);
});

test('signals that do not fit return null', () => {
  assert.equal(decodeSignal(hexToBytes('00 00'), 2, intel(8, 16)), null);
  assert.equal(decodeSignal(hexToBytes('00'), 1, moto(7, 16)), null);
  assert.equal(decodeSignal(hexToBytes('00'), 1, intel(0, 0)), null);
  assert.equal(decodeSignal(hexToBytes('00'), 1, intel(64, 1)), null);
  assert.equal(decodeSignal(new Uint8Array(9), 9, intel(0, 8)), null);
  assert.equal(decodeSignal(hexToBytes('00 00 00 00 00 00 00 00'), 8, intel(60, 8)), null);
});
