// The frame of the web page (web/js/app.js) with the real index.html: tabs, the pills and
// banners at the top, and what is asked when the connection opens. The pages themselves have
// their own tests (page_*.test.mjs). The tests follow each other on one page, as a visit does.

import assert from 'node:assert/strict';
import { after, before, test } from 'node:test';

import { FakeWebSocket, byText, control, hasText, installBrowser, press, until } from './fake_browser.mjs';
import { startDashboard } from './mock_dashboard.mjs';

let dash;
let browser;
before(async () => {
  dash = await startDashboard();
  browser = installBrowser({ page: true, speed: 5 });
  await import('../../web/js/app.js');
});
after(async () => {
  browser.stopTimers();
  await dash.quiet();  // a page may still be loading
  browser.uninstall();
  dash.stop();
});

const el = (id) => document.getElementById(id);
const view = () => el('view');
const ws = () => FakeWebSocket.last;
const message = (extra) => ws().message({ t: 'live', gen: 1, pg: 1, page: 0, pages: 2, can: {}, v: [], ...extra });
const go = async (id, heading) => {
  location.hash = `#/${id}`;
  await until(() => hasText(view(), 'h2', heading), `the ${id} page`);
};

test('opens on Live, with a tab for every page', async () => {
  await until(() => hasText(view(), 'h2', 'Values'), 'the Live page');
  assert.deepEqual(el('tabs').children.map((a) => a.textContent), ['Live', 'Display', 'Logs', 'Profiles', 'CAN', 'Network', 'Update']);
  assert.equal(el('tabs').querySelector('.on').getAttribute('aria-current'), 'page');
  assert.equal(document.title, 'Live - MX5 Dash');
  assert.equal(ws().url, 'ws://dash.test/ws');
  assert.equal(el('conn-pill').textContent, 'Connecting…');
  assert.equal(el('offline').hidden, true);
});

test('a new connection sends the time of the phone and asks what runs there', async () => {
  ws().open();
  assert.equal(el('conn-pill').textContent, 'Connected');
  await until(() => dash.asked('POST /api/time').length && dash.asked('GET /api/info').length);
  assert.ok(Math.abs(dash.asked('POST /api/time')[0].body.now - Date.now()) < 5000);
});

test('the CAN pill says what the bus does', () => {
  const pill = (extra) => {
    message(extra);
    return [el('can-pill').textContent, el('can-pill').className];
  };
  assert.deepEqual(pill({ demo: true, can: { data: true } }), ['Demo values', 'pill info']);
  assert.deepEqual(pill({ can: { data: true, kbps: 500 } }), ['CAN 500 kbit/s', 'pill ok']);
  assert.deepEqual(pill({ can: { state: 'failed' } }), ['CAN fault', 'pill bad']);
  assert.deepEqual(pill({ can: { state: 'bus-off' } }), ['CAN error', 'pill bad']);
  assert.deepEqual(pill({ can: { state: 'errors' } }), ['CAN error', 'pill bad']);
  assert.deepEqual(pill({ can: { state: 'errors', data: true, kbps: 500, lo: true, wait: 9 } }), ['CAN error', 'pill bad']);
  assert.deepEqual(pill({ can: { state: 'detecting' } }), ['CAN: finding speed', 'pill warn']);
  assert.deepEqual(pill({ can: { state: 'running' } }), ['No CAN data', 'pill warn']);
  assert.deepEqual(pill({ can: undefined }), ['No CAN data', 'pill warn']);
  assert.equal(el('can-pill').hidden, false);
  ws().message({ t: 'other' });
});

test('a lost connection shows, and goes when it is back', async () => {
  ws().drop();
  assert.equal(el('conn-pill').textContent, 'Reconnecting…');
  assert.equal(el('offline').hidden, false);
  assert.equal(el('can-pill').hidden, true);
  const old = ws();
  await until(() => ws() !== old, 'a new connection');
  ws().open();
  assert.equal(el('offline').hidden, true);
});

test('a new version gets a dot on the Update tab', () => {
  message({ upd: '9.0.0' });
  const tab = el('tabs').children.at(-1);
  assert.equal(tab.title, 'Version 9.0.0 is available');
  assert.ok(tab.querySelector('.dot'));
  message({});
  assert.equal(el('tabs').querySelector('.dot'), null);
});

test('every tab opens, and an unknown address is Live', async () => {
  await go('network', 'Home network or hotspot');
  await go('update', 'Updates from the internet');
  await go('can', 'CAN sniffer');
  await go('profiles', 'Add a profile');
  await go('display', 'Pages');
  assert.equal(document.title, 'Display - MX5 Dash');
  await go('nowhere?x=1', 'Values');
  assert.equal(el('tabs').querySelector('.on').textContent, 'Live');
});

test('a changed profile means the values are fetched again', async () => {
  const n = dash.asked('GET /api/catalog').length;
  message({ pg: 2 });
  await until(() => dash.asked('GET /api/catalog').length > n);
});

test('unsaved changes: the browser asks before it closes, and Profiles before it leaves', async () => {
  assert.equal(window.fire('beforeunload').defaultPrevented, false);
  await go('display', 'Pages');
  control(view(), 'Pixel shift').click();
  assert.equal(window.fire('beforeunload').defaultPrevented, true);

  await go('profiles', 'Add a profile');
  assert.equal(window.fire('beforeunload').defaultPrevented, false, 'the draft of Display is kept, but it is not open');
  const advanced = view().querySelectorAll('details').find((d) => d.textContent.startsWith('Advanced'));
  advanced.open = true;
  await until(() => hasText(advanced, 'h3', 'CAN speed (kbit/s)'), 'Advanced');
  press(advanced, '250');
  location.hash = '#/live';
  press(await until(() => document.body.querySelector('.overlay'), 'the question'), 'Stay');
  await until(() => location.hash === '#/profiles');
  assert.ok(hasText(view(), 'h2', 'Add a profile'));
  location.hash = '#/live';
  press(await until(() => document.body.querySelector('.overlay'), 'the question'), 'Leave');
  await until(() => hasText(view(), 'h2', 'Values'), 'the Live page');
});

test('a page that cannot load says why, and can be tried again', async () => {
  dash.answers['GET /api/screen'] = { status: 500, json: { error: 'The storage is busy.' } };
  await go('display', 'This page could not load');
  assert.ok(hasText(view(), 'p', 'The storage is busy.'));
  delete dash.answers['GET /api/screen'];
  press(view(), 'Try again');
  await until(() => hasText(view(), 'h2', 'Pages'), 'the Display page');
});

const connectAgain = async () => {
  const old = ws();
  old.drop();
  window.fire('online');
  ws().open();
  assert.notEqual(ws(), old);
};

test('without a profile that works the page says so, until there is one', async () => {
  const banner = el('noprofile');
  assert.equal(banner.hidden, true);
  const info = { firmware: {}, device: {}, profile: { loaded: false, fromSeed: false, problem: 'It is not known which profile was in use.' } };
  dash.answers['GET /api/info'] = { json: info };
  await connectAgain();
  await until(() => !banner.hidden, 'the banner');
  assert.equal(banner.className, 'banner banner-bad');
  assert.match(banner.textContent, /no values and NO ALERTS\. It is not known which profile was in use\. Choose/);
  message({ pg: 1 });
  info.profile = { loaded: true, fromSeed: true, problem: "Files of profile 'me442' are missing." };
  message({ pg: 2 });  // another profile was loaded
  await until(() => banner.className === 'banner banner-warn', 'the other text');
  assert.match(banner.textContent, /uses its built-in copy, without changes of your own\. Files of/);
  info.profile = { loaded: true, fromSeed: false, problem: '' };
  message({ pg: 3 });
  await until(() => banner.hidden, 'the banner to go');
  message({ pg: 1 });
  delete dash.answers['GET /api/info'];
});

test('settings of the screen that cannot be read: the page says that the alerts are off, until they are there', async () => {
  const banner = el('noscreen');
  assert.equal(banner.hidden, true);
  const info = { firmware: {}, device: { screenUnread: true }, profile: { loaded: true } };
  dash.answers['GET /api/info'] = { json: info };
  await connectAgain();
  await until(() => !banner.hidden, 'the banner');
  assert.match(banner.textContent, /WITHOUT your alerts\. Nothing was erased\. Restart it first/);
  message({ pg: 1 });
  info.device = {};
  message({ pg: 2 });  // somebody saved
  await until(() => banner.hidden, 'the banner to go');
  message({ pg: 1 });
  delete dash.answers['GET /api/info'];
});

test('safe mode shows until a save or a restart ends it', async () => {
  dash.answers['GET /api/info'] = { json: { firmware: {}, device: { safeMode: true, safeReason: '3 crashes in a row' } } };
  await connectAgain();
  await until(() => !el('safemode').hidden, 'the banner');
  assert.match(el('safemode-text').textContent, /^Safe mode: the dashboard restarted after 3 crashes in a row\. It shows the standard screen, with your own profile and alerts\./);
  message({ safe: true });
  assert.equal(el('safemode').hidden, false);
  message({});
  assert.equal(el('safemode').hidden, true, 'a save left safe mode');

  Object.assign(dash.answers['GET /api/info'].json, {
    device: { safeMode: true, safeReason: '6 crashes in a row', safeNoValues: true }, profile: { loaded: false, problem: 'Safe mode.' },
  });
  await connectAgain();
  await until(() => /after 6 crashes in a row\. .* there are no values and NO ALERTS\./.test(el('safemode-text').textContent), 'the other text');
  assert.equal(el('noprofile').hidden, true, 'one banner says it');

  dash.answers['GET /api/info'].json.device.safeReason = undefined;
  await connectAgain();
  await until(() => /restarted after crashes in a row\./.test(el('safemode-text').textContent), 'the text without a reason');
  dash.answers['POST /api/restart'] = { status: 500 };
  el('safemode-restart').click();
  await until(() => dash.asked('POST /api/restart').length === 1);
  dash.answers['POST /api/restart'] = { json: { ok: true } };
  el('safemode-restart').click();
  await until(() => el('safemode').hidden, 'the banner to go');
});

test('new software on the dashboard: the page offers to reload', async () => {
  dash.answers['GET /api/info'] = { json: { firmware: { web: 'another page' }, device: {} } };
  assert.equal(el('newpage').hidden, true);
  window.fire('online');
  ws().open();
  await until(() => !el('newpage').hidden, 'the banner');
  byText(el('newpage'), 'button', 'Reload').click();
  assert.equal(location.reloads, 1);
});
