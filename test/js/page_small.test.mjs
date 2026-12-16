// The Live, CAN and Network tabs against the mock server (tools/mock_server.mjs).

import assert from 'node:assert/strict';
import { after, afterEach, before, beforeEach, test } from 'node:test';

import { byText, control, enter, hasText, press, until, wait } from './fake_browser.mjs';
import { pageBench, startDashboard } from './mock_dashboard.mjs';
import { api } from '../../web/js/api.js';
import * as canPage from '../../web/js/pages/can.js';
import * as livePage from '../../web/js/pages/live.js';
import * as networkPage from '../../web/js/pages/network.js';

let dash;
let bench;
let view;
let live;
before(async () => { dash = await startDashboard(); });
after(() => dash.stop());
beforeEach(() => {
  bench = pageBench(dash);
  ({ view, live } = bench);
});
afterEach(() => bench.close());

const open = (page, ctx) => bench.open(page, ctx);
const toasted = (text) => bench.toasted(text);

// ---- Live --------------------------------------------------------------------------------------

const CATALOG = {
  pg: 1, profile: { name: 'Test ECU' },
  values: [
    { key: 'rpm', label: 'RPM', unit: '', decimals: 0, available: true, min: 0, max: 12000 },
    { key: 'clt', label: 'Coolant', unit: '°C', decimals: 1, available: true, min: -40, max: 150 },
    { key: '5:X', label: 'X', unit: 'V', decimals: 2, available: false },
  ],
};
const tile = (i) => view.querySelectorAll('.value')[i];
const canRow = (name) => {
  const dt = byText(view, 'dt', name);
  return dt.parentNode.children[dt.parentNode.children.indexOf(dt) + 1].textContent;
};

test('Live: the values, and which one is missing or out of range', async () => {
  await open(livePage, { catalog: { get: async () => CATALOG } });
  assert.equal(byText(view, 'p', 'Test ECU').textContent, 'Test ECU');
  assert.ok(tile(2).textContent.includes('Not in the CAN data of this profile'));
  live.say({ v: [2000, 85.26, null] });
  assert.equal(tile(0).querySelector('.num').textContent, '2000');
  assert.equal(tile(1).querySelector('.num').textContent, '85.3');
  assert.equal(tile(2).querySelector('.num').textContent, '--');

  live.say({ v: [null, 400, null] });
  assert.ok(tile(0).classList.contains('stale'));
  const odd = tile(1).querySelector('.odd');
  assert.equal(odd.textContent, 'Outside -40.0 to 150.0 °C: check the profile');
  assert.equal(odd.hidden, true, 'not after a moment only');
  await until(() => {
    live.say({ v: [null, 400, null] });
    return !odd.hidden;
  }, 'the mark');
  assert.ok(tile(1).classList.contains('odd'));
  live.say({ v: [1, 400, null], demo: true });
  assert.equal(odd.hidden, true, 'demo values do not count');
  assert.ok(!tile(0).classList.contains('stale'));
  live.say({ t: 'other', v: [5] });
  assert.equal(tile(0).querySelector('.num').textContent, '1');
});

test('Live: what the CAN bus does', async () => {
  await open(livePage, { catalog: { get: async () => CATALOG } });
  live.say({ can: { state: 'running', kbps: 500, rx: 12, data: true, err: 0, fpm: 0, win: 60 } });
  assert.deepEqual(['State', 'Speed', 'Mode', 'Frames', 'Data'].map(canRow), [
    'running', '500 kbit/s', 'Normal (acknowledges, never sends)', '12', 'Receiving']);
  live.say({ can: { state: 'failed', lo: true } });
  assert.deepEqual(['State', 'Speed', 'Mode', 'Frames', 'Data'].map(canRow), [
    'failed: the CAN controller did not start; trying again', 'not known yet', 'Listen only (never acknowledges)', '0', 'Nothing in the last half second']);
  live.say({ can: undefined });
  assert.equal(canRow('State'), '?');
});

test('Live: changes the page on the screen', async () => {
  await open(livePage, { catalog: { get: async () => CATALOG } });
  press(view, '▶', 'button');
  assert.equal(dash.asked('POST /api/page').length, 0, 'nothing known yet');
  live.say({ page: 1, pages: 3 });
  assert.ok(hasText(view, 'div', 'Screen shows page 2 of 3'));
  assert.equal(byText(view, 'button', '2').getAttribute('aria-pressed'), 'true');
  dash.answers['POST /api/page'] = { json: { ok: true } };
  control(view, 'Next page').click();
  control(view, 'Previous page').click();
  press(view, '1');
  live.say({ page: 2, pages: 3 });
  control(view, 'Next page').click();
  await until(() => dash.asked('POST /api/page').length === 4);
  assert.deepEqual(dash.asked('POST /api/page').map((r) => r.body.index), [2, 0, 0, 0]);
  dash.answers['POST /api/page'] = { status: 400, json: { error: 'That page does not exist.' } };
  press(view, '3');
  await toasted('That page does not exist.');
  live.say({ page: 0, pages: 1 });
  assert.equal(control(view, 'Next page').disabled, true);
});

test('Live: the remote control', async () => {
  await open(livePage, { catalog: { get: async () => CATALOG } });
  control(view, 'Up: brighter').click();
  await until(() => dash.asked('POST /api/nav').length);
  assert.deepEqual(dash.asked('POST /api/nav')[0].body, { action: 'up' });
  dash.offline = true;
  control(view, 'Down: dimmer').click();
  await toasted('The dashboard is not reachable.');
});

test('Live: the demo switch follows the dashboard', async () => {
  await open(livePage);
  const demo = () => control(view, 'Demo values');
  await until(() => hasText(view, 'label', /^Demo values/), 'the switch');
  assert.equal(demo().checked, true, 'as /api/info says');
  demo().click();
  live.say({ demo: true });  // from before the switch was set
  await toasted('Demo values off.');
  assert.equal(demo().checked, false);
  demo().click();
  demo().click();  // a second tap while the first is on its way
  await toasted('Demo values on');
  assert.deepEqual(dash.asked('POST /api/demo').map((r) => r.body.on), [false, true]);
  assert.equal(demo().checked, true);
  live.say({ demo: false });
  assert.equal(demo().checked, false);

  dash.answers['POST /api/demo'] = { status: 500 };
  demo().click();
  await toasted('The dashboard answered 500.');
  assert.equal(demo().checked, false, 'back to how it is');
  delete dash.answers['POST /api/demo'];
  await api('POST', '/api/demo', { on: true });
});

test('Live: without /api/info there is still a switch; without a catalog a reason', async () => {
  dash.answers['GET /api/info'] = { status: 500 };
  await open(livePage, { catalog: { get: async () => { throw new Error('No profile.'); } } });
  await until(() => hasText(view, 'label', /^Demo values/), 'the switch');
  assert.equal(control(view, 'Demo values').checked, false);
  assert.ok(hasText(view, 'p', 'No profile.'));
});

test('Live: another profile brings other values; a profile may have none', async () => {
  let values = CATALOG.values;
  let asked = 0;
  const catalog = { get: async (force) => { asked += force ? 1 : 0; return { ...CATALOG, pg: 1 + asked, values }; } };
  await open(livePage, { catalog });
  values = [];
  live.say({ pg: 2 });
  live.say({ pg: 2 });
  await until(() => hasText(view, 'p', 'The profile has no values.'));
  assert.equal(asked, 1);
  bench.leave();
  assert.equal(live.listeners.size, 0);
});

// ---- CAN -----------------------------------------------------------------------------------------

const rows = () => view.querySelectorAll('.frame');
const rowOf = (id) => rows().find((r) => r.querySelector('.fid').textContent === id);

test('CAN: every ID, with the name and the signals of the profile', async () => {
  await open(canPage);
  await until(() => rows().length > 1, 'frames');
  const row = rowOf('0x300');
  assert.equal(row.querySelector('.fname').textContent, 'ME1_1');
  assert.equal(row.querySelectorAll('.byte').length, 8);
  assert.equal(rowOf('0x7E8').querySelector('.fname').textContent, 'unknown');
  assert.match(byText(view, 'div', /on the bus/).textContent, /IDs on the bus \(\d+ in the DBC\)/);

  row.querySelector('.frame-row').click();
  await until(() => rowOf('0x300').querySelector('dl'), 'the signals');
  assert.ok(hasText(rowOf('0x300'), 'dt', 'RPM'));
  rowOf('0x7E8').querySelector('.frame-row').click();
  assert.ok(hasText(rowOf('0x7E8'), 'p', 'The profile has no signals in this ID.'));
  rowOf('0x300').querySelector('.frame-row').click();
  assert.equal(rowOf('0x300').querySelector('dl'), null);
});

test('CAN: the filter takes an ID in hex or decimal, and names', async () => {
  await open(canPage);
  await until(() => rows().length > 1, 'frames');
  const filter = (text) => {
    enter(control(view, 'Filter'), text);
    return rows().map((r) => r.querySelector('.fid').textContent);
  };
  const all = filter('').length;
  assert.deepEqual(filter('0x7e8'), ['0x7E8']);
  assert.deepEqual(filter('2024'), ['0x7E8']);
  assert.deepEqual(filter('me1_5'), ['0x304']);
  assert.deepEqual(filter(' CLT '), ['0x304']);
  assert.deepEqual(filter('nothing has this'), []);
  assert.ok(hasText(view, 'p', 'No ID matches the filter.'));
  filter('');
  control(view, 'Only IDs that are not in the DBC').click();
  assert.deepEqual(rows().map((r) => r.querySelector('.fid').textContent), ['0x7E8']);
  control(view, 'Only IDs that are not in the DBC').click();
  assert.equal(rows().length, all);
});

test('CAN: changed bytes light up, old frames are dimmed, and a frame can be too short', async () => {
  const frame = (data, extra) => ({ id: 0x300, ext: false, dlc: data.length / 2, data, hz: 9.96, n: 5, age: 10, ...extra });
  let frames = [frame('0000')];
  let untracked = 0;
  dash.answers['GET /api/frames'] = () => ({ json: { ids: frames.length, untracked, frames } });
  await open(canPage);
  await until(() => rows().length === 1);
  assert.equal(view.querySelectorAll('.changed').length, 0, 'the first look shows no change');
  assert.equal(byText(view, 'span', '10.0/s').className, 'frate small muted');
  frames = [frame('0001', { hz: 49.6 })];
  await until(() => view.querySelector('.changed'));
  assert.equal(view.querySelector('.changed').textContent, '01');
  assert.ok(hasText(view, 'span', '50/s'));

  frames = [frame('0001', { age: 3000 }), { ...frame('', { dlc: 0 }), id: 0x18FF50E5, ext: true }];
  untracked = 3;
  await until(() => rows().length === 2);
  assert.ok(rows()[0].classList.contains('stale'));
  assert.ok(hasText(rows()[0], 'span', '3 s ago'));
  assert.equal(rows()[1].querySelector('.fid').textContent, '0x18FF50E5');
  assert.ok(hasText(view, 'div', '2 IDs on the bus (1 in the DBC) · 3 frames of IDs that did not fit'));
  frames = [frame('')];
  await until(() => rows().length === 1);
  rows()[0].querySelector('.frame-row').click();
  assert.ok(hasText(view, 'p', 'No signal fits in this frame.'));
  frames = [];
  await until(() => hasText(view, 'p', /^No CAN frames yet\./));
});

test('CAN: pause, clear the counters, and wait while the page is not seen', async () => {
  await open(canPage);
  await until(() => rows().length > 1, 'frames');
  press(view, 'Pause');
  await wait(50);  // the poll that was on its way
  let n = dash.asked('GET /api/frames').length;
  await wait(100);
  assert.equal(dash.asked('GET /api/frames').length, n);
  control(view, 'Only IDs that are not in the DBC').click();
  assert.ok(hasText(view, 'div', / · paused$/));
  press(view, 'Resume');
  press(view, 'Clear counters');
  await toasted('Counters cleared.');
  dash.answers['POST /api/frames/reset'] = { status: 500, json: { error: 'Busy.' } };
  press(view, 'Clear counters');
  await toasted('Busy.');

  dash.answers['GET /api/frames'] = { status: 503, json: { error: 'The dashboard is busy.' } };
  await until(() => hasText(view, 'div', 'No answer from the dashboard (The dashboard is busy.).'));
  document.visibilityState = 'hidden';
  await wait(50);
  n = dash.asked('GET /api/frames').length;
  await wait(150);
  assert.equal(dash.asked('GET /api/frames').length, n);
  document.visibilityState = 'visible';
  await until(() => dash.asked('GET /api/frames').length > n);
});

test('CAN: without a catalog the IDs still show', async () => {
  await open(canPage, { catalog: { get: async () => { throw new Error('No profile.'); } } });
  await until(() => rows().length > 1, 'frames');
  assert.equal(dash.requests.filter((r) => r.path.includes('mapping.json')).length, 0);
});

// ---- Network -------------------------------------------------------------------------------------

const wifi = (settings = {}, status = {}) => ({
  json: {
    settings: {
      ap: { ssid: 'MX5-Dash', mode: 'always', minutes: 10, defaultPassword: false }, sta: { enabled: false, ssid: '', hasPassword: false },
      hostname: 'mx5dash', ...settings,
    },
    status: {
      ap: { on: true, ssid: 'MX5-Dash', ip: '192.168.4.1', clients: 1, offInS: 0, defaultPassword: false },
      sta: { enabled: false, state: 'off', ssid: '', ip: '', rssi: 0, problem: '', retryInS: 0 }, hostname: 'mx5dash', ...status,
    },
  },
});
const card = (title) => view.children.find((c) => c.querySelector('h2, summary').textContent === title);

test('Network: the state of both networks', async () => {
  await open(networkPage);
  assert.equal(canRow('You are on'), "The dashboard's own Wi-Fi");
  assert.equal(canRow('Dashboard Wi-Fi'), 'MX5-Dash (1 device on it)');
  assert.equal(canRow('Address'), 'http://192.168.4.1/  or  http://mx5dash.local/');
  assert.equal(canRow('Home network'), 'Not used');
  assert.ok(view.textContent.includes('still has its default password'));

  const sta = (extra) => ({ enabled: true, ssid: 'Home', ip: '10.0.0.7', rssi: -60, problem: '', retryInS: 0, state: 'connected', ...extra });
  dash.answers['GET /api/wifi'] = wifi({}, { sta: sta(), ap: { on: true, ssid: 'A', ip: '192.168.4.1', clients: 0, offInS: 61 } });
  await until(() => hasText(view, 'dt', 'Turns off in'), 'the next look');
  assert.equal(canRow('Turns off in'), '2 min (if nobody is connected)');
  assert.equal(canRow('Dashboard Wi-Fi'), 'A (no device on it)');
  assert.equal(canRow('Home network'), 'Connected: Home');
  assert.equal(canRow('Address there'), 'http://10.0.0.7/');
  assert.equal(canRow('Signal'), 'Good (-60 dBm)');
  for (const [rssi, word] of [[-55, 'Excellent'], [-67, 'Good'], [-75, 'Fair'], [-76, 'Weak']]) {
    dash.answers['GET /api/wifi'] = wifi({}, { sta: sta({ rssi }) });
    await until(() => canRow('Signal') === `${word} (${rssi} dBm)`, word);
  }
  dash.answers['GET /api/wifi'] = wifi({}, { sta: sta({ state: 'waiting', problem: 'Not found.', retryInS: 24 }), ap: { on: false } });
  await until(() => view.textContent.includes('Not found. Next try in 24 s.'));
  assert.equal(canRow('Home network'), 'Not connected, trying again soon: Home');
  assert.equal(canRow('Dashboard Wi-Fi'), 'Off');
  dash.answers['GET /api/wifi'] = { status: 500, json: { error: 'Busy.' } };
  await until(() => hasText(view, 'p', 'Busy.'));
});

test('Network: search, pick a network and save it', async () => {
  await open(networkPage);
  const home = card('Home network or hotspot');
  control(home, 'Use a home network or hotspot').click();
  press(home, 'Save');
  assert.deepEqual(bench.toasts.at(-1), ['Enter the name of the network.', 'bad']);

  let looks = 0;
  const networks = [{ ssid: 'Home', rssi: -52, open: false }, { ssid: 'Cafe', rssi: -84, open: true }];
  dash.answers['GET /api/wifi/scan'] = () => ({ json: looks++ ? { running: false, networks } : { running: true, networks: [] } });
  press(home, 'Search for networks');
  assert.ok(hasText(home, 'p', 'Looking for networks…'));
  assert.equal(byText(home, 'button', 'Searching…').disabled, true);
  await until(() => hasText(home, 'div', /^Cafeopen$/), 'the networks');
  home.querySelectorAll('button').find((b) => b.textContent.startsWith('Home')).click();
  assert.equal(control(home, 'Network name').value, 'Home');
  enter(control(home, 'Password'), 'hunter22');
  press(home, 'Save');
  await toasted('Saved. The dashboard connects to that network now.');
  assert.deepEqual(dash.asked('PUT /api/wifi')[0].body, { sta: { enabled: true, ssid: 'Home', password: 'hunter22' }, page: { open: false } });
  await until(() => canRow('Home network') === 'Connected: Home');
  assert.equal(control(card('Home network or hotspot'), 'Password').placeholder, 'Unchanged (saved)');

  enter(control(home, 'Network name'), 'Other');
  press(home, 'Reset');
  assert.equal(control(home, 'Network name').value, 'Home');
  press(home, 'Save');
  await until(() => dash.asked('PUT /api/wifi').length === 2);
  assert.deepEqual(dash.asked('PUT /api/wifi')[1].body, { sta: { enabled: true, ssid: 'Home' }, page: { open: false } }, 'the saved password stays');
  control(home, 'Use a home network or hotspot').click();
  press(home, 'Save');
  await toasted('Saved. The home network is no longer used.');
});

test('Network: a search that finds nothing, or fails', async () => {
  dash.answers['GET /api/wifi'] = wifi({ sta: { enabled: true, ssid: 'Home', hasPassword: false } });
  dash.answers['POST /api/wifi/scan'] = { json: { ok: true } };
  dash.answers['GET /api/wifi/scan'] = { json: { running: false, networks: [] } };
  await open(networkPage);
  const home = card('Home network or hotspot');
  assert.equal(control(home, 'Password').placeholder, 'Empty for an open network');
  press(home, 'Search for networks');
  await until(() => hasText(home, 'p', 'No networks found.'));
  dash.answers['GET /api/wifi/scan'] = { status: 500, json: { error: 'The radio is busy.' } };
  press(home, 'Search for networks');
  await toasted('The radio is busy.');
  assert.ok(hasText(home, 'button', 'Search for networks'));
});

test('Network: open the page from the home network too', async () => {
  dash.answers['GET /api/wifi'] = wifi({ sta: { enabled: true, ssid: 'Home', hasPassword: false }, page: { open: false, hasPassword: false } });
  dash.answers['PUT /api/wifi'] = { json: { ok: true } };
  await open(networkPage);
  const home = card('Home network or hotspot');
  const toggle = () => control(home, 'Open the page from this network too');
  assert.equal(toggle().disabled, true, 'not on an open network');
  assert.ok(hasText(home, 'div', /^Only on a network with a Wi-Fi password/));
  enter(control(home, 'Password'), 'hunter22');
  assert.equal(toggle().disabled, false);
  toggle().click();
  press(home, 'Save');
  assert.deepEqual(bench.toasts.at(-1), ['Choose a password for the page.', 'bad']);
  enter(control(home, 'Password for the page'), 'garage door');
  press(home, 'Save');
  await until(() => dash.asked('PUT /api/wifi').length === 1);
  assert.deepEqual(dash.asked('PUT /api/wifi')[0].body, {
    sta: { enabled: true, ssid: 'Home', password: 'hunter22' }, page: { open: true, password: 'garage door' },
  });

  dash.answers['GET /api/wifi'] = wifi({ sta: { enabled: true, ssid: 'Home', hasPassword: true }, page: { open: true, hasPassword: true } },
    { sta: { enabled: true, ssid: 'Home', state: 'connected', ip: '10.0.0.7', rssi: -60, problem: '', retryInS: 0 } });
  await until(() => hasText(view, 'dd', 'Open, with its password'));
  await until(() => toggle().checked);
  assert.equal(control(home, 'Password for the page').placeholder, 'Unchanged (saved)');
  press(home, 'Save');
  await until(() => dash.asked('PUT /api/wifi').length === 2);
  assert.deepEqual(dash.asked('PUT /api/wifi')[1].body.page, { open: true }, 'the saved password stays');
  toggle().click();
  press(home, 'Save');
  await until(() => dash.asked('PUT /api/wifi').length === 3);
  assert.deepEqual(dash.asked('PUT /api/wifi')[2].body.page, { open: false });
});

// As a phone on the home network sees it, after logging in.
async function openElsewhere() {
  const answer = wifi({ sta: { enabled: true, ssid: 'Home', hasPassword: true }, page: { open: true, hasPassword: true } },
    { sta: { enabled: true, ssid: 'Home', state: 'connected', ip: '10.0.0.7', rssi: -60, problem: '', retryInS: 0 } });
  answer.json.ownWifi = false;
  dash.answers['GET /api/wifi'] = answer;
  dash.answers['PUT /api/wifi'] = { json: { ok: true } };
  await open(networkPage);
}

test('Network: from the home network to another one', async () => {
  await openElsewhere();
  const home = card('Home network or hotspot');
  assert.equal(canRow('You are on'), "Home, not the dashboard's own Wi-Fi");
  assert.ok(!hasText(home, 'span', /^Open the page from this network too/), 'only on the own Wi-Fi');
  assert.ok(hasText(home, 'p', /connect to the dashboard's own Wi-Fi \(MX5-Dash\) and open http:\/\/192\.168\.4\.1\/\.$/));
  press(home, 'Save');
  await toasted('Saved. The dashboard connects to that network now.');
  assert.deepEqual(dash.asked('PUT /api/wifi')[0].body, { sta: { enabled: true, ssid: 'Home' } }, 'nothing changes: no question');

  enter(control(home, 'Network name'), 'Phone');
  enter(control(home, 'Password'), 'hunter22');
  press(home, 'Save');
  let dialog = await bench.dialog();
  assert.ok(hasText(dialog, 'h2', 'Connect to Phone?'));
  press(dialog, 'Cancel');
  await wait(10);
  assert.equal(dash.asked('PUT /api/wifi').length, 1);
  press(home, 'Save');
  press(await bench.dialog(), 'Connect');
  await until(() => dash.asked('PUT /api/wifi').length === 2);
  assert.deepEqual(dash.asked('PUT /api/wifi')[1].body, { sta: { enabled: true, ssid: 'Phone', password: 'hunter22' } });
  control(home, 'Use a home network or hotspot').click();
  press(home, 'Save');
  dialog = await bench.dialog();
  assert.ok(hasText(dialog, 'h2', 'Leave Home?'));
  press(dialog, 'Leave');
  await until(() => dash.asked('PUT /api/wifi').length === 3);
  assert.deepEqual(dash.asked('PUT /api/wifi')[2].body, { sta: { enabled: false } });
});

test('Network: from the home network, the Wi-Fi of the dashboard needs the password once more', async () => {
  await openElsewhere();
  const ap = card('Dashboard Wi-Fi');
  enter(control(ap, 'New password'), 'long enough');
  press(ap, 'Save');
  assert.deepEqual(bench.toasts.at(-1), ['Enter the password for this page.', 'bad']);
  enter(control(ap, 'Password for this page'), 'garage door');
  press(ap, 'Save');
  await toasted('Saved.');
  const { body } = dash.asked('PUT /api/wifi')[0];
  assert.deepEqual([body.ap.password, body.pagePassword, body.page], ['long enough', 'garage door', undefined]);
});

test('Network: a field you are in is not drawn again, until you save', async () => {
  dash.answers['GET /api/wifi'] = wifi({ sta: { enabled: true, ssid: 'Home', hasPassword: true } });
  dash.answers['PUT /api/wifi'] = { json: { ok: true } };
  await open(networkPage);
  const home = card('Home network or hotspot');
  const name = control(home, 'Network name');
  name.focus();
  const looks = dash.asked('GET /api/wifi').length;
  await until(() => dash.asked('GET /api/wifi').length > looks + 1);
  assert.equal(control(home, 'Network name'), name);
  press(home, 'Save');
  await until(() => control(home, 'Network name') !== name, 'what was saved');
});

test('Network: the Wi-Fi of the dashboard itself', async () => {
  await open(networkPage);
  const ap = card('Dashboard Wi-Fi');
  ap.open = true;
  assert.equal(control(ap, 'Network name').value, 'MX5-Dash');
  press(ap, 'After start only');
  assert.equal(ap.open, true, 'stays open when it is drawn again');
  enter(control(ap, 'Minutes after start'), 15);
  enter(control(ap, 'Name on the network'), 'Blue-MX5');
  press(ap, 'Save');
  await toasted('Saved.');
  assert.deepEqual(dash.asked('PUT /api/wifi')[0].body, { ap: { ssid: 'MX5-Dash', mode: 'timeout', minutes: 15 }, hostname: 'blue-mx5' });
  await until(() => canRow('Address').includes('blue-mx5'));

  enter(control(ap, 'New password'), 'short');
  press(ap, 'Save');
  press(await bench.dialog(), 'Cancel');
  await wait(10);
  assert.equal(dash.asked('PUT /api/wifi').length, 1);
  press(ap, 'Save');
  press(await bench.dialog(), 'Change');
  await toasted("The dashboard's Wi-Fi password must be 8 to 63 characters.");
  assert.equal(control(ap, 'New password').value, 'short', 'the edit is kept');
  enter(control(ap, 'New password'), 'long enough');
  press(ap, 'Save');
  press(await bench.dialog(), 'Change');
  await toasted('Saved. Connect your phone to the new Wi-Fi.');
  assert.equal(dash.asked('PUT /api/wifi').at(-1).body.ap.password, 'long enough');

  press(ap, 'Always');
  enter(control(ap, 'Network name'), 'x');
  press(ap, 'Reset');
  assert.equal(control(ap, 'Network name').value, 'MX5-Dash');
});
