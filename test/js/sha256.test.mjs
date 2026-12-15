import { test } from 'node:test';
import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { sha256Hex } from '../../web/js/profile/sha256.js';

const node = (bytes) => createHash('sha256').update(bytes).digest('hex');

test('sha256Hex: the standard test vectors', () => {
  const enc = new TextEncoder();
  assert.equal(sha256Hex(new Uint8Array(0)), 'e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855');
  assert.equal(sha256Hex(enc.encode('abc')), 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad');
  assert.equal(sha256Hex(enc.encode('abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq')),
    '248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1');
});

test('sha256Hex: the same as node:crypto around the block edges and for a large file', () => {
  let seed = 7;
  const random = (n) => Uint8Array.from({ length: n }, () => (seed = (seed * 1103515245 + 12345) >>> 0) >>> 24);
  for (const n of [1, 55, 56, 57, 63, 64, 65, 119, 120, 128, 1000, 300000]) {
    const bytes = random(n);
    assert.equal(sha256Hex(bytes), node(bytes), `${n} bytes`);
  }
});
