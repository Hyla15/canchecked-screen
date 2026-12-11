// The JS signal encoder (tools/can_encode.mjs) against the shared encoder vectors. The C++
// encoder (lib/dashcore encoder.h) is checked against the same file in test/test_encoder,
// so both write the same bytes.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { bytesToHex, encodeSignal } from '../../tools/can_encode.mjs';
import { decodeSignal, hexToBytes } from '../../web/js/dbc/decode.js';
import { root } from '../../tools/make_profile.mjs';

const readJson = (rel) => JSON.parse(readFileSync(join(root, rel), 'utf8'));
const spaced = (bytes) => bytesToHex(bytes).replace(/(..)(?=.)/g, '$1 ');

test('shared encoder vectors (JS encoder)', () => {
  const { cases } = readJson('test/fixtures/encode_vectors.json');
  assert.ok(cases.length >= 60);
  assert.equal(new Set(cases.map((c) => c.name)).size, cases.length, 'case names are unique');
  for (const c of cases) {
    const bytes = hexToBytes(c.before);
    assert.equal(bytes.length, c.dlc, c.name);
    const ok = encodeSignal(bytes, c.sig, c.value);
    if (c.after === null) {
      assert.equal(ok, false, c.name);
      assert.equal(spaced(bytes), c.before, `${c.name}: the frame stays as it was`);
    } else {
      assert.equal(ok, true, c.name);
      assert.equal(spaced(bytes), c.after, c.name);
    }
  }
});

test('encoding then decoding gives the value back (decode vectors)', () => {
  const { signals } = readJson('test/fixtures/decode_vectors.json');
  for (const v of signals) {
    if (v.expect === null) continue;
    const bytes = new Uint8Array(v.dlc);
    assert.ok(encodeSignal(bytes, v.sig, v.expect), v.name);
    const back = decodeSignal(bytes, v.dlc, v.sig);
    assert.ok(Math.abs(back - v.expect) <= 1e-9 * Math.max(1, Math.abs(v.expect)), `${v.name}: ${back}`);
  }
});
