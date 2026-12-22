// The page of a dashboard whose storage cannot be opened (tools/mock_server.mjs --storage=error):
// it says so, nothing is saved, and only the user erases the storage. The tests follow each other.

import assert from 'node:assert/strict';
import { after, before, test } from 'node:test';

import { FakeWebSocket, byText, hasText, installBrowser, press, until } from './fake_browser.mjs';
import { startDashboard } from './mock_dashboard.mjs';

let dash;
let browser;
before(async () => {
  dash = await startDashboard({ options: ['--storage=error'] });
  browser = installBrowser({ page: true, speed: 5 });
  await import('../../web/js/app.js');
  await until(() => FakeWebSocket.last, 'the connection');
  FakeWebSocket.last.open();
});
after(async () => {
  browser.stopTimers();
  await dash.quiet();
  browser.uninstall();
  dash.stop();
});

const el = (id) => document.getElementById(id);
const question = () => until(() => document.body.querySelector('.overlay'), 'the question');
const request = async (method, path, body) => {
  const res = await dash.real(dash.base + path, { method, headers: { 'Content-Type': 'application/json' }, body: body && JSON.stringify(body) });
  return { status: res.status, json: await res.json() };
};
const connectAgain = () => {
  FakeWebSocket.last.drop();
  window.fire('online');
  FakeWebSocket.last.open();
};

test('the page says that the storage cannot be opened, and that nothing is lost', async () => {
  await until(() => !el('nostorage').hidden, 'the banner');
  assert.match(el('nostorage-text').textContent, /cannot be opened\. Nothing in it was erased\. .* NO ALERTS, and nothing can be saved\./);
  assert.equal(el('noprofile').hidden, true, 'one banner says it');
  assert.equal(el('newstorage').hidden, true);
  location.hash = '#/profiles';
  await until(() => hasText(el('view'), 'p', 'The storage with your settings, profiles and pictures cannot be opened.'), 'the Profiles tab');
});

test('nothing is saved, and what saves nothing still works', async () => {
  for (const [method, path, body] of [['PUT', '/api/wifi', {}], ['PUT', '/api/screen', {}], ['POST', '/api/update/previous', { version: '0.4.0' }]]) {
    const { status, json } = await request(method, path, body);
    assert.equal(status, 503, path);
    assert.match(json.error, /cannot be opened\. Nothing can be saved now\.$/);
  }
  assert.equal((await request('POST', '/api/page', { index: 1 })).status, 200);
  assert.equal((await request('POST', '/api/storage/erase', {})).status, 400, 'not without saying so');
});

test('the storage is erased only after a question', async () => {
  press(document.body, 'Erase the storage…');
  assert.match((await question()).textContent, /ALL settings, profiles and pictures on the dashboard are lost for good\./);
  press(await question(), 'Cancel');
  await dash.quiet();
  assert.equal(dash.asked('POST /api/storage/erase').length, 0);

  dash.answers['POST /api/storage/erase'] = { status: 500, json: { ok: false, error: 'The storage could not be erased.' } };
  press(document.body, 'Erase the storage…');
  press(await question(), 'Erase everything');
  await until(() => hasText(el('toasts'), 'div', 'The storage could not be erased.'), 'why not');
  assert.equal(el('nostorage-buttons').hidden, false);

  delete dash.answers['POST /api/storage/erase'];
  press(document.body, 'Erase the storage…');
  press(await question(), 'Erase everything');
  await until(() => /has been erased\. .* new Wi-Fi password: see its screen\./.test(el('nostorage-text').textContent), 'what comes next');
  assert.equal(el('nostorage-buttons').hidden, true);
  // The mock server "restarts" for five seconds.
  const { json } = await until(() => request('GET', '/api/info').catch(() => null), 'the new start');
  assert.equal(json.device.storage, 'new');
  assert.equal(json.profile.loaded, true);
  assert.equal((await request('POST', '/api/storage/erase', { erase: true })).status, 409, 'it works again');
});

test('a storage that was empty: the page says so once', async () => {
  dash.answers['GET /api/info'] = { json: { firmware: {}, device: { storage: 'new' }, profile: { loaded: true } } };
  connectAgain();
  await until(() => !el('newstorage').hidden, 'the message');
  assert.equal(el('nostorage').hidden, true);
  byText(el('newstorage'), 'button', 'OK').click();
  assert.equal(el('newstorage').hidden, true);
  const asked = dash.asked('GET /api/info').length;
  connectAgain();
  await until(() => dash.asked('GET /api/info').length > asked, 'asked again');
  await dash.quiet();
  assert.equal(el('newstorage').hidden, true);
});

test('a restart: which Wi-Fi password it has afterwards', async () => {
  dash.answers['GET /api/info'].json.device.storage = 'error';
  connectAgain();
  await until(() => !el('nostorage').hidden, 'the banner');
  dash.answers['POST /api/restart'] = { json: { ok: true } };
  press(el('nostorage'), 'Restart');
  await until(() => /^The dashboard restarts\. .* see its screen\.$/.test(el('nostorage-text').textContent), 'the text');
});
