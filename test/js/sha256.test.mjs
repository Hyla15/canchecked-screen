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

test('hmacSha256: the same as node:crypto, also for keys longer than a block', async () => {
  const { createHmac } = await import('node:crypto');
  const { hmacSha256, toHex } = await import('../../web/js/profile/sha256.js');
  let seed = 11;
  const random = (n) => Uint8Array.from({ length: n }, () => (seed = (seed * 1103515245 + 12345) >>> 0) >>> 24);
  for (const k of [0, 1, 20, 32, 63, 64, 65, 131]) {
    for (const n of [0, 1, 32, 55, 56, 64, 100, 1000]) {
      const key = random(k);
      const data = random(n);
      assert.equal(toHex(hmacSha256(key, data)), createHmac('sha256', key).update(data).digest('hex'), `key ${k}, data ${n}`);
    }
  }
  // RFC 4231, test case 2.
  const enc = new TextEncoder();
  assert.equal(toHex(hmacSha256(enc.encode('Jefe'), enc.encode('what do ya want for nothing?'))),
    '5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843');
});

test('pbkdf2Sha256: the same as node:crypto, also longer than one block of output', async () => {
  const { pbkdf2Sync } = await import('node:crypto');
  const { pbkdf2Sha256, toHex } = await import('../../web/js/profile/sha256.js');
  const enc = new TextEncoder();
  for (const [password, salt, rounds, length] of [
    ['password', 'salt', 1, 32], ['password', 'salt', 2, 32], ['password', 'salt', 4096, 32],
    ['passwordPASSWORDpassword', 'saltSALTsaltSALTsaltSALTsaltSALTsalt', 4096, 40],
    ['', 'salt', 3, 64], ['a'.repeat(100), '', 5, 20], ['garage door', '0123456789abcdef0123456789abcdef', 10000, 32],
  ]) {
    assert.equal(toHex(pbkdf2Sha256(enc.encode(password), enc.encode(salt), rounds, length)),
      pbkdf2Sync(password, salt, rounds, length, 'sha256').toString('hex'), `${password} ${rounds} ${length}`);
  }
});

test('the hash of a password: with the rounds of a new one and of one that was set before', async () => {
  const { pbkdf2Sync } = await import('node:crypto');
  const { passwordHash } = await import('../../web/js/model/page_session.js');
  // As src/net/page_password.cpp: PBKDF2 of the password with the salt's hex text.
  const salt = '5f1e7c00aa0b44d2c3e8d9f00112233a';
  for (const [password, rounds] of [['garage door', 10000], ['wachtwoord €ü 🚗', 10000], ['x'.repeat(64), 10000], ['garage door', 100000]]) {
    const started = performance.now();
    const hash = passwordHash(password, { salt, rounds });
    const ms = performance.now() - started;
    assert.equal(hash, pbkdf2Sync(Buffer.from(password, 'utf8'), salt, rounds, 32, 'sha256').toString('hex'), `${password} ${rounds}`);
    assert.ok(ms < 0.2 * rounds, `${Math.round(ms)} ms`);
  }
});
