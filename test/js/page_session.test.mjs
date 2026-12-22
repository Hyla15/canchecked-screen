// What the page works out for another network than the dashboard's own Wi-Fi (web/js/model/page_session.js),
// against the same examples as the dashboard's side (test/test_page_session).

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';

import {
  PageSession, deviceSecret, loginProof, passwordHash, sessionKey, sessionProof,
} from '../../web/js/model/page_session.js';
import { sha256Hex } from '../../web/js/profile/sha256.js';

const examples = JSON.parse(readFileSync(new URL('../fixtures/page_session.json', import.meta.url), 'utf8'));

test('logging in and starting a session, as the dashboard works it out', () => {
  const { password, salt, rounds, hash, devices, secret, login, session } = examples;
  assert.equal(passwordHash(password, { salt, rounds }), hash);
  assert.equal(loginProof(hash, login.challenge), login.proof);
  assert.equal(deviceSecret(hash, devices), secret);
  assert.equal(sessionProof(secret, session.challenge), session.proof);
  assert.equal(sessionKey(secret, session.challenge, session.id), session.key);
});

test('the code of every kind of request', () => {
  assert.ok(examples.requests.length >= 5);
  for (const { method, uri, contentType, counter, content, header } of examples.requests) {
    const session = new PageSession(examples.session.id, examples.session.key);
    session.counter = counter - 1;
    const hash = content ? sha256Hex(new TextEncoder().encode(content)) : undefined;
    assert.equal(session.code({ method, uri, contentType: contentType || undefined, hash }), header, `${method} ${uri}`);
  }
});

test('every request gets the next number', () => {
  const session = new PageSession(examples.session.id, examples.session.key);
  const line = { method: 'GET', uri: '/api/info' };
  const codes = [session.code(line), session.code(line), session.code(line)];
  assert.deepEqual(codes.map((c) => c.split('.')[1]), ['1', '2', '3']);
  assert.equal(new Set(codes.map((c) => c.split('.')[3])).size, 3);
  assert.ok(codes.every((c) => c.length <= 157));
});
