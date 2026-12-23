// A tab whose files do not come (web/js/app.js), after an update of the dashboard or without a connection. Which files
// come only a real browser can tell: tools/page_update.mjs plays these cases there.

import assert from 'node:assert/strict';
import { after, before, test } from 'node:test';

import { FakeWebSocket, byText, hasText, installBrowser, press, until } from './fake_browser.mjs';
import { startDashboard } from './mock_dashboard.mjs';

let dash;
let browser;
before(async () => {
  dash = await startDashboard();
  browser = installBrowser({ page: true, speed: 5 });
  // As index.html has it (tools/web_page.py), for a file that is not there.
  const list = document.createElement('meta');
  list.setAttribute('name', 'later');
  list.setAttribute('content', '/js/model/gone.js,/js/pages/display.js');
  document.body.append(list);
  await import('../../web/js/app.js');
  await until(() => hasText(view(), 'h2', 'Values'), 'the Live page');
});
after(async () => {
  browser.stopTimers();
  await dash.quiet();
  browser.uninstall();
  dash.stop();
});

const view = () => document.getElementById('view');
const says = (text) => until(() => view().querySelectorAll('p').some((p) => p.textContent.startsWith(text)), text);
const connect = () => {
  window.fire('online');
  FakeWebSocket.last.open();
};

test('without a connection it says so, and the other tabs open', async () => {
  dash.offline = true;
  location.hash = '#/display';
  await says('The Display tab was not loaded yet. The dashboard is not reachable.');
  assert.equal(document.title, 'Display - MX5 Dash');
  assert.ok(byText(view(), 'button', 'Try again'));
  dash.offline = false;
  location.hash = '#/network';
  await until(() => hasText(view(), 'h2', 'Home network or hotspot'), 'the Network page');
});

test('left while it loads: the tab that was opened after it stays', async () => {
  dash.answers['GET /api/info'] = () => new Promise((r) => { setTimeout(() => r({ json: { firmware: {}, device: {} } }), 500); });
  location.hash = '#/display';
  await until(() => document.title.startsWith('Display'));
  location.hash = '#/can';
  await until(() => hasText(view(), 'h2', 'CAN sniffer'), 'the CAN page');
  await dash.quiet();
  assert.ok(hasText(view(), 'h2', 'CAN sniffer'));
  assert.equal(document.title, 'CAN - MX5 Dash');
  delete dash.answers['GET /api/info'];
});

test('the dashboard has them, and still they do not come: Try again, and in the end a reload', async () => {
  connect();
  location.hash = '#/display';
  await says('The files of the Display tab did not come.');
  for (let tries = 0; !hasText(view(), 'button', 'Reload'); tries++) {
    assert.ok(tries < 4);
    press(view(), 'Try again');
    await says('The files of the Display tab did not come.');
  }
  press(view(), 'Reload');
  assert.equal(location.reloads, 1);
});

test('after an update of the dashboard: new software, and only a reload helps', async () => {
  dash.answers['GET /api/info'] = { json: { firmware: { web: 'another page' }, device: {} } };
  location.hash = '#/live';
  await until(() => hasText(view(), 'h2', 'Values'), 'the Live page');
  assert.equal(window.fire('beforeunload').defaultPrevented, false);
  location.hash = '#/display';
  await says('The dashboard has new software. Reload the page to open the Display tab.');
  assert.equal(document.getElementById('newpage').hidden, false);
  assert.equal(hasText(view(), 'button', 'Try again'), false);
  press(view(), 'Reload');
  assert.equal(location.reloads, 2);
});
