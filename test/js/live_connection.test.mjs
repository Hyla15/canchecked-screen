// The live connection (web/js/live.js): it comes back by itself, whatever the phone does.

import assert from 'node:assert/strict';
import { afterEach, beforeEach, mock, test } from 'node:test';

import { FakeWebSocket, installBrowser } from './fake_browser.mjs';
import { CONNECT_MS, LiveConnection, SILENCE_MS, reconnectDelay } from '../../web/js/live.js';

let browser;
let live;
let states;
let key;  // what the dashboard answers when the connection asks for the live key

beforeEach(() => {
  mock.timers.enable({ apis: ['setTimeout', 'setInterval', 'Date'] });
  browser = installBrowser();
  key = async () => 'secret';
  live = new LiveConnection('ws://dash.test/ws', () => key());
  states = [];
  live.onState((s) => states.push(s));
  live.start();
});
afterEach(() => {
  mock.timers.reset();
  browser.uninstall();
});

const ws = () => FakeWebSocket.last;
const made = () => FakeWebSocket.all.length;
const settled = () => new Promise((r) => { setImmediate(r); });

test('waits longer after each failed attempt, up to 4 s', () => {
  assert.deepEqual([-1, 0, 1, 2, 3, 4, 50].map(reconnectDelay), [500, 500, 1000, 2000, 4000, 4000, 4000]);
});

test('connects, passes every message on and remembers the last live one', () => {
  const got = [];
  const off = live.on((m) => got.push(m));
  assert.equal(ws().url, 'ws://dash.test/ws');
  ws().open();
  ws().message({ t: 'live', page: 1 });
  ws().message({ t: 'other' });
  ws().message('{broken');
  for (const nothing of ['null', '5', '"live"', 'true']) ws().message(nothing);
  assert.deepEqual(got, [{ t: 'live', page: 1 }, { t: 'other' }]);

  const late = [];
  live.on((m) => late.push(m));
  assert.deepEqual(late, [{ t: 'live', page: 1 }], 'a page that opens later gets the last values at once');
  off();
  ws().message({ t: 'live', page: 2 });
  assert.equal(got.length, 2);
  assert.equal(late.length, 2);
});

test('tells its state, until a listener has enough', () => {
  const some = [];
  const off = live.onState((s) => some.push(s));
  ws().open();
  off();
  ws().drop();
  assert.deepEqual(states, ['connecting', 'open', 'reconnecting']);
  assert.deepEqual(some, ['connecting', 'open']);
});

test('gives the live key first, the new one after each connect', async () => {
  ws().open();
  await settled();
  assert.deepEqual(ws().sent, [{ t: 'key', key: 'secret' }]);
  key = async () => 'another';
  live.reconnectNow();
  assert.deepEqual(ws().sent, [], 'not before it is open');
  ws().open();
  await settled();
  assert.deepEqual(ws().sent, [{ t: 'key', key: 'another' }]);
});

test('without an answer about the key it connects again; older firmware has no key', async () => {
  key = async () => { throw new Error('not reachable'); };
  ws().open();
  await settled();
  assert.equal(live.state, 'reconnecting');
  key = async () => undefined;
  mock.timers.tick(500);
  assert.equal(made(), 2);
  ws().open();
  await settled();
  assert.equal(live.state, 'open');
  assert.deepEqual(ws().sent, []);
});

test('a key that comes after the connection was replaced goes nowhere', async () => {
  let give;
  key = () => new Promise((r) => { give = r; });
  ws().open();
  const old = ws();
  live.reconnectNow();
  give('late');
  await settled();
  assert.deepEqual([old.sent, ws().sent], [[], []]);
});

test('paused: no connection, whatever the phone does, until it may go on', () => {
  ws().open();
  live.pause();
  assert.equal(live.state, 'paused');
  assert.equal(ws().readyState, FakeWebSocket.CLOSED);
  window.fire('online');
  document.fire('visibilitychange');
  mock.timers.tick(20000);
  assert.equal(made(), 1);
  live.resume();
  assert.equal(made(), 2);
  ws().open();
  assert.equal(live.state, 'open');
});

test('connects again after a drop, with growing pauses, and starts over once it worked', () => {
  for (const pause of [500, 1000, 2000, 4000, 4000]) {
    const n = made();
    ws().drop();
    mock.timers.tick(pause - 1);
    assert.equal(made(), n, `not before ${pause} ms`);
    mock.timers.tick(1);
    assert.equal(made(), n + 1);
  }
  ws().open();
  ws().drop();
  const n = made();
  mock.timers.tick(500);
  assert.equal(made(), n + 1);
});

test('an error closes the connection; an old connection that closes later changes nothing', () => {
  ws().open();
  const old = ws();
  live.reconnectNow();
  assert.notEqual(ws(), old);
  ws().open();
  old.onclose();
  assert.equal(live.state, 'open');
  ws().onerror();
  assert.equal(live.state, 'reconnecting');
});

test('a browser that cannot make a WebSocket is tried again', () => {
  ws().drop();
  FakeWebSocket.refuse = true;
  mock.timers.tick(500);
  assert.equal(made(), 1);
  FakeWebSocket.refuse = false;
  mock.timers.tick(1000);
  assert.equal(made(), 2);
});

test('a silent connection is replaced', () => {
  ws().open();
  mock.timers.tick(SILENCE_MS);
  assert.equal(made(), 1);
  ws().message({ t: 'live' });
  mock.timers.tick(SILENCE_MS);
  assert.equal(made(), 1, 'a message starts the wait again');
  mock.timers.tick(1000);
  assert.equal(made(), 2);
  assert.equal(live.state, 'reconnecting');
});

test('a connection that stays "connecting" is replaced', () => {
  mock.timers.tick(CONNECT_MS);
  assert.equal(made(), 1);
  mock.timers.tick(1000);
  assert.equal(made(), 2);
  ws().drop();
  mock.timers.tick(499);
  assert.equal(made(), 2, 'between two attempts there is none to replace');
});

test('back from the lock screen or online again: at once', () => {
  ws().drop();
  document.visibilityState = 'hidden';
  document.fire('visibilitychange');
  assert.equal(made(), 1);
  document.visibilityState = 'visible';
  document.fire('visibilitychange');
  assert.equal(made(), 2);
  ws().open();
  document.fire('visibilitychange');
  assert.equal(made(), 2, 'an open connection stays');
  window.fire('online');
  assert.equal(made(), 3);
});
