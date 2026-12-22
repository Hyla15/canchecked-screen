// The page on another network than the dashboard's own Wi-Fi: closed, or open after logging in.
// The whole page (web/js/app.js) against the mock server, which has the rules of the firmware
// (dashcore/request_guard); the rules themselves are tested in test/test_request_guard. The codes of the
// requests: request_codes.test.mjs.

import assert from 'node:assert/strict';
import { after, before, test } from 'node:test';

import { Device, logIn as logInApart } from './coded_device.mjs';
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

// A request as it is, without a code.
const ask = (method, path, body, headers = {}) => dash.real(base + path, {
  method, headers: { ...(method === 'GET' ? {} : { 'Content-Type': 'application/json' }), ...headers },
  body: body === undefined ? undefined : JSON.stringify(body),
});
// Another tab of the device that the page is on.
const otherTab = () => Device.start(base, localStorage.getItem('dash.device'));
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
  assert.equal((await ask('POST', '/api/login/challenge')).status, 403);
  await atHome({ page: { open: true, password: 'garage door' } });
  press(lock(), 'Try again');
  await until(() => title() === 'Log in');
});

test('without a code nothing is read or changed', async () => {
  for (const path of ['/api/info', '/api/wifi', '/api/screen', '/api/catalog']) assert.equal((await ask('GET', path)).status, 401, path);
  assert.equal((await ask('POST', '/api/demo', { on: false })).status, 401);
  assert.equal((await ask('GET', '/api/info', undefined, { 'X-Dash-Code': 'guess' })).status, 401);
  assert.equal((await ask('GET', '/')).status, 200, 'the page itself has no secrets');
  assert.match((await ask('GET', '/')).headers.get('content-security-policy'), /frame-ancestors 'none'$/);
});

test('a wrong password, and the right one; neither crosses the network', async () => {
  await logIn('garden door');
  await until(() => hasText(lock(), 'p', 'That is not the password.'));
  await logIn('garage door');
  await until(() => hasText(el('view'), 'h2', 'Values'), 'the Live page');
  const sent = JSON.stringify(dash.requests.map((r) => r.body));
  assert.ok(dash.requests.some((r) => r.path === '/api/login/challenge'));
  assert.ok(!sent.includes('garden door') && !sent.includes('garage door'), sent);
  assert.equal(lock().hidden, true);
  assert.equal(el('tabs').hidden, false);
  const ws = FakeWebSocket.last;
  ws.open();
  assert.equal(el('conn-pill').textContent, 'Connected');
  await until(() => ws.sent.length, 'the live key');
  const tab = await otherTab();
  const { live } = await (await tab.ask('GET', '/api/info')).json();
  assert.deepEqual(ws.sent, [{ t: 'key', key: live }]);
});

test('logged in, but passwords, the way back in and a firmware file only on the own Wi-Fi', async () => {
  const tab = await otherTab();
  const put = async (change) => (await tab.ask('PUT', '/api/wifi', change)).status;
  assert.equal(await put({ page: { open: false } }), 403);
  assert.equal(await put({ page: { open: false }, pagePassword: 'garage door' }), 403);
  assert.equal(await put({ ap: { minutes: 20 } }), 403);
  assert.equal(await put({ ap: { minutes: 20 }, pagePassword: 'garage door' }), 403, 'not with the password either');
  assert.equal(await put({ hostname: 'other' }), 403);
  assert.equal(await put({ sta: { enabled: true, networks: [{ ssid: 'Phone', password: 'hunter22' }] } }), 403);
  // What is left: choosing, turning off and forgetting the networks that are saved.
  await atHome({ sta: { enabled: true, networks: [{ ssid: 'Home', password: 'hunter22' }, { ssid: 'Phone', password: 'hunter33' }] } });
  assert.equal(await put({ sta: { networks: [{ ssid: 'Home' }] } }), 200);
  assert.equal(await put({ sta: { enabled: false } }), 200);
  assert.equal((await tab.ask('POST', '/api/demo', { on: true })).status, 200);

  const upload = await tab.ask('POST', '/api/update', new Uint8Array(64));
  assert.equal(upload.status, 403);
  assert.match((await upload.json()).error, /only be installed on the dashboard's own Wi-Fi/);
  assert.equal((await tab.ask('POST', '/api/update/check')).status === 403, false, 'from the internet: from anywhere');
  const update = await tab.ask('GET', '/api/update');
  assert.equal(update.status, 200);
  assert.equal((await update.json()).ownWifi, false);
});

test('an answer counts once and gives no key, and an older page is told to reload', async () => {
  const challenge = await (await ask('POST', '/api/login/challenge')).json();
  assert.deepEqual(Object.keys(challenge).sort(), ['challenge', 'ok', 'rounds', 'salt']);
  assert.match(challenge.challenge, /^[0-9a-f]{64}$/);
  const first = await logInApart(base, 'garage door');
  assert.equal(first.status, 200);
  assert.deepEqual(Object.keys(first.answer).sort(), ['devices', 'ok']);
  assert.equal(first.secret, localStorage.getItem('dash.device'), 'every device works out the same');
  const again = await ask('POST', '/api/login', first.sent);
  assert.equal(again.status, 409, 'an answer that was overheard');
  assert.deepEqual(Object.keys(await again.json()).sort(), ['error', 'ok']);
  for (const old of [{ password: 'garage door' }, { challenge: challenge.challenge, answer: first.sent.proof }]) {
    const res = await ask('POST', '/api/login', old);
    assert.equal(res.status, 400);
    assert.deepEqual(await res.json(), { ok: false, error: "This page is older than the dashboard's software: reload it." });
  }
  assert.equal((await ask('POST', '/api/login', { challenge: 'made up', proof: first.sent.proof })).status, 409);
});

test('logging every device out: only on the own Wi-Fi, and the password stays', async () => {
  const secret = localStorage.getItem('dash.device');
  const tab = await otherTab();
  const here = await tab.ask('POST', '/api/wifi/logout');
  assert.equal(here.status, 403);
  assert.deepEqual(await here.json(), { ok: false, error: "This can only be done on the dashboard's own Wi-Fi." });
  assert.equal((await tab.ask('GET', '/api/info')).status, 200, 'still logged in');
  await elsewhere(false);
  assert.equal((await ask('POST', '/api/wifi/logout')).status, 200);
  await elsewhere(true);
  assert.equal((await tab.ask('GET', '/api/info')).status, 401, 'the session is over');
  await assert.rejects(otherTab(), /401 Log in again\./, 'and the old secret starts no other');
  window.fire('online');
  FakeWebSocket.last.open();
  await until(() => title() === 'Log in');
  await logIn('garage door');
  await until(() => hasText(el('view'), 'h2', 'Values'), 'the same password');
  assert.notEqual(localStorage.getItem('dash.device'), secret);
  FakeWebSocket.last.open();
  await until(() => FakeWebSocket.last.sent.length, 'the live key');
});

test('a new password locks the page that is open', async () => {
  await atHome({ page: { password: 'another door' } });
  window.fire('online');  // the dashboard closed the live connection; the page connects again
  FakeWebSocket.last.open();
  await until(() => title() === 'Log in');
  assert.equal(el('view').hidden, true);
  assert.equal(localStorage.getItem('dash.device'), null, 'the old secret is gone');
  assert.equal(FakeWebSocket.last.readyState, FakeWebSocket.CLOSED);
  const made = FakeWebSocket.all.length;
  window.fire('online');
  await wait(50);
  assert.equal(FakeWebSocket.all.length, made, 'it does not keep trying');
});

test('five wrong passwords: a pause, but not on the own Wi-Fi', async () => {
  for (let i = 0; i < 5; i++) assert.equal((await logInApart(base, 'guess')).status, 403);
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
