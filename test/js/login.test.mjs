// The page on another network than the dashboard's own Wi-Fi: closed, or open after logging in.
// The whole page (web/js/app.js) against the mock server, which has the rules of the firmware
// (dashcore/request_guard); the rules themselves are tested in test/test_request_guard.

import assert from 'node:assert/strict';
import { after, before, test } from 'node:test';

import { FakeWebSocket, control, enter, hasText, installBrowser, press, until, wait } from './fake_browser.mjs';
import { startDashboard } from './mock_dashboard.mjs';

const RealWebSocket = globalThis.WebSocket;  // not in Node 20

let dash;
let browser;
let base;
before(async () => {
  dash = await startDashboard({ options: ['--elsewhere'] });
  base = dash.base;
  browser = installBrowser({ page: true, speed: 5 });
  await import('../../web/js/app.js');
});
after(async () => {
  browser.stopTimers();
  await dash.quiet();
  browser.uninstall();
  dash.stop();
});

const el = (id) => document.getElementById(id);
const lock = () => el('lock');
const title = () => (lock().hidden ? '' : lock().querySelector('h2').textContent);

// A request as it is, without the page's key.
const ask = (method, path, body, headers = {}) => dash.real(base + path, {
  method, headers: { ...(method === 'GET' ? {} : { 'Content-Type': 'application/json' }), ...headers },
  body: body === undefined ? undefined : JSON.stringify(body),
});
const elsewhere = (on) => ask('POST', '/__elsewhere', { on });
// A change of the settings on the dashboard's own Wi-Fi, by another phone.
async function atHome(change) {
  await elsewhere(false);
  const res = await ask('PUT', '/api/wifi', change);
  await elsewhere(true);
  assert.equal(res.status, 200, await res.text());
}
async function logIn(password) {
  enter(control(lock(), 'Password for the page'), password);
  press(lock(), 'Log in');
}

test('closed until it is opened on the own Wi-Fi', async () => {
  await until(() => title() === 'The page is closed on this network');
  assert.equal(el('view').hidden, true);
  assert.equal(el('tabs').hidden, true);
  assert.equal(el('conn-pill').textContent, 'Locked');
  assert.equal(el('offline').hidden, true);
  const n = dash.requests.length;
  press(lock(), 'Try again');
  await until(() => dash.requests.length > n && title() === 'The page is closed on this network');
  assert.equal((await ask('POST', '/api/login', { password: 'anything' })).status, 403);
  await atHome({ page: { open: true, password: 'garage door' } });
  press(lock(), 'Try again');
  await until(() => title() === 'Log in');
});

test('without the key nothing is read or changed', async () => {
  for (const path of ['/api/info', '/api/wifi', '/api/screen', '/api/catalog']) assert.equal((await ask('GET', path)).status, 401, path);
  assert.equal((await ask('POST', '/api/demo', { on: false })).status, 401);
  assert.equal((await ask('GET', '/api/info', undefined, { 'X-Dash-Key': 'guess' })).status, 401);
  assert.equal((await ask('GET', '/')).status, 200, 'the page itself has no secrets');
  assert.equal((await ask('GET', '/')).headers.get('content-security-policy'), "frame-ancestors 'none'");
});

test('a wrong password, and the right one', async () => {
  await logIn('garden door');
  await until(() => hasText(lock(), 'p', 'That is not the password.'));
  await logIn('garage door');
  await until(() => hasText(el('view'), 'h2', 'Values'), 'the Live page');
  assert.equal(lock().hidden, true);
  assert.equal(el('tabs').hidden, false);
  const ws = FakeWebSocket.last;
  ws.open();
  assert.equal(el('conn-pill').textContent, 'Connected');
  await until(() => ws.sent.length, 'the live key');
  const key = localStorage.getItem('dash.key');
  const { live } = await (await ask('GET', '/api/info', undefined, { 'X-Dash-Key': key })).json();
  assert.deepEqual(ws.sent, [{ t: 'key', key: live }]);
});

test('logged in, but the locks themselves need more', async () => {
  const key = { 'X-Dash-Key': localStorage.getItem('dash.key') };
  const put = async (change) => (await ask('PUT', '/api/wifi', change, key)).status;
  assert.equal(await put({ page: { open: false } }), 403, 'only on the own Wi-Fi');
  assert.equal(await put({ page: { open: false }, pagePassword: 'garage door' }), 403);
  assert.equal(await put({ ap: { minutes: 20 } }), 403, 'the password once more');
  assert.equal(await put({ hostname: 'other', pagePassword: 'garden door' }), 403);
  assert.equal(await put({ ap: { minutes: 20 }, pagePassword: 'garage door' }), 200);
  assert.equal(await put({ sta: { enabled: true, networks: [{ ssid: 'Phone', password: 'hunter22' }] } }), 200);
  assert.equal((await ask('POST', '/api/demo', { on: true }, key)).status, 200);
  assert.equal((await ask('POST', '/api/update/install', { version: '0.4.0' }, key)).status, 403, 'the default Wi-Fi password');
});

test('a new password locks the page that is open', async () => {
  await atHome({ page: { password: 'another door' } });
  window.fire('online');  // the dashboard closed the live connection; the page connects again
  FakeWebSocket.last.open();
  await until(() => title() === 'Log in');
  assert.equal(el('view').hidden, true);
  assert.equal(FakeWebSocket.last.readyState, FakeWebSocket.CLOSED);
  const made = FakeWebSocket.all.length;
  window.fire('online');
  await wait(50);
  assert.equal(FakeWebSocket.all.length, made, 'it does not keep trying');
});

test('five wrong passwords: a pause, but not on the own Wi-Fi', async () => {
  for (let i = 0; i < 5; i++) assert.equal((await ask('POST', '/api/login', { password: 'guess' })).status, 403);
  await logIn('another door');
  await until(() => hasText(lock(), 'p', /^Too many wrong passwords\. Try again in \d+ s\.$/));
  await elsewhere(false);
  assert.equal((await ask('GET', '/api/info')).status, 200);
  assert.deepEqual(await (await ask('POST', '/api/login', { password: 'guess' })).json(), { ok: true }, 'says nothing about the password');
  await elsewhere(true);
});

test('another name than the dashboard\'s own gets nothing, also to read', async () => {
  await elsewhere(false);
  const { request } = await import('node:http');
  const status = (host, path) => new Promise((resolve, reject) => {
    request(base + path, { headers: { Host: host } }, (res) => { res.resume(); resolve(res.statusCode); }).on('error', reject).end();
  });
  for (const host of ['mx5dash.evil.com', 'mx5dash.local.evil.com', 'mx5dash.lan', 'evil.example']) {
    assert.equal(await status(host, '/api/info'), 403, host);
  }
  for (const host of ['192.168.4.1', 'mx5dash', 'MX5Dash.local', 'localhost:8466']) assert.equal(await status(host, '/api/info'), 200, host);
  await elsewhere(true);
});

test('no live values without the live key, on every network', { skip: !RealWebSocket }, async () => {
  await elsewhere(false);
  const { live } = await (await ask('GET', '/api/info')).json();
  const connect = async (...messages) => {
    const ws = new RealWebSocket(`${base.replace('http', 'ws')}/ws`);
    const got = { messages: 0, closed: false, ws };
    ws.onmessage = () => { got.messages++; };
    ws.onclose = () => { got.closed = true; };
    await new Promise((resolve, reject) => { ws.onopen = resolve; ws.onerror = reject; });
    ws.onerror = null;
    for (const m of messages) ws.send(JSON.stringify(m));
    return got;
  };
  const silent = await connect();
  const nav = await connect({ t: 'nav', a: 'right' });
  const wrong = await connect({ t: 'key', key: 'guess' });
  const right = await connect({ t: 'key', key: live });
  const page = (await (await ask('GET', '/api/screen')).json()).config.activePage;
  await until(() => right.messages > 3 && wrong.closed);
  assert.deepEqual([silent.messages, nav.messages, wrong.messages], [0, 0, 0]);
  assert.equal((await (await ask('GET', '/api/screen')).json()).config.activePage, page);
  assert.equal(page, 0, 'no command over the WebSocket');
  for (const c of [silent, nav, right]) c.ws.close();
  await elsewhere(true);
});
