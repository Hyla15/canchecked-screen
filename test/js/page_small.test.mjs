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
  pg: 1, profile: { id: 'test', name: 'Test ECU' },
  values: [
    { key: 'rpm', label: 'RPM', unit: '', decimals: 0, available: true, min: 0, max: 12000, signal: 'EngineSpeed' },
    { key: 'clt', label: 'Coolant', unit: '°C', decimals: 1, available: true, min: -40, max: 150, signal: 'Coolant' },
    { key: '5:X', label: 'X', unit: 'V', decimals: 2, available: false },
  ],
};
const tile = (i) => view.querySelectorAll('.value')[i];
const canRow = (name) => {
  const dt = byText(view, 'dt', name);
  return dt.parentNode.children[dt.parentNode.children.indexOf(dt) + 1].textContent;
};

test('Live: the values in the chosen units', async () => {
  const { config } = await (await fetch('/api/screen')).json();
  const screen = { gen: 1, config: { ...config, units: { temperature: 'degF' } }, warnings: [] };
  dash.answers['GET /api/screen'] = { json: screen };
  await open(livePage, { catalog: { get: async () => CATALOG } });
  live.say({ v: [2000, 85.26, null] });
  assert.equal(tile(0).querySelector('.num').textContent, '2000');
  assert.equal(tile(1).querySelector('.num').textContent, '185');
  assert.equal(tile(1).querySelector('.unit').textContent, '°F');
  assert.equal(tile(1).querySelector('.odd').textContent, 'Outside -40 to 302 °F: check the profile');
  live.say({ v: [null, null, null] });
  assert.equal(tile(1).querySelector('.num').textContent, '--');
});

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

test('Live: the values come after all when the first request failed', async () => {
  let tries = 0;
  const get = async () => {
    if (++tries < 3) throw new Error('Not reachable.');
    return CATALOG;
  };
  await open(livePage, { catalog: { get } });
  live.say({ v: [3000] });
  assert.ok(hasText(view, 'p', 'Not reachable.'));
  await until(() => view.querySelectorAll('.value').length === 3, 'the values');
  assert.equal(tile(0).querySelector('.num').textContent, '3000');
  bench.leave();
  await wait(400);
  assert.equal(tries, 3, 'not asked again');
});

test('Live: another profile brings other values; one without signals says so, and where to go', async () => {
  let values = CATALOG.values;
  let asked = 0;
  const catalog = { get: async (force) => { asked += force ? 1 : 0; return { ...CATALOG, pg: 1 + asked, values }; } };
  const went = [];
  await open(livePage, { catalog, navigate: (tab) => went.push(tab) });
  assert.ok(!hasText(view, 'button', 'Open Profiles'));
  values = [{ key: 'g_lat', label: 'G lat', unit: 'g', decimals: 2, available: true }, { ...CATALOG.values[0], available: false, signal: undefined }];
  live.say({ pg: 1, v: [2000, 85, null] });
  live.say({ pg: 2, v: [0.3, 1, null] });
  assert.equal(tile(0).querySelector('.num').textContent, '2000', 'a value of the new profile is not shown under a name of the old one');
  live.say({ pg: 2 });
  await until(() => hasText(view, 'div', /^The profile "Test ECU" has no signals of an ECU yet, so there are no engine values and NO ALERTS\./));
  press(view, 'Open Profiles');
  assert.deepEqual(went, ['profiles']);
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
  const [before] = rows();
  frames = [frame('0001', { hz: 49.6 })];
  await until(() => view.querySelector('.changed'));
  assert.equal(rows()[0], before, 'the same row: a click between two updates lands');
  assert.equal(view.querySelector('.changed').textContent, '01');
  assert.ok(hasText(view, 'span', '50/s'));

  frames = [frame('0001', { age: 3000 }), { ...frame('', { dlc: 0 }), id: 0x18FF50E5, ext: true }];
  untracked = 3;
  await until(() => rows().length === 2);
  assert.ok(rows()[0].classList.contains('stale'));
  assert.ok(hasText(rows()[0], 'span', '3 s ago'));
  assert.equal(rows()[1].querySelector('.fid').textContent, '0x18FF50E5');
  assert.ok(hasText(view, 'div', '2 IDs on the bus (1 in the DBC) · more IDs than the dashboard can keep apart: 3 messages of the others are not shown. Clear counters to begin again'));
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
  assert.ok(rows()[0].closest('.list').classList.contains('old'), 'and the rows do not look like those of now');
  document.visibilityState = 'hidden';
  await wait(50);
  n = dash.asked('GET /api/frames').length;
  await wait(150);
  assert.equal(dash.asked('GET /api/frames').length, n);
  document.visibilityState = 'visible';
  await until(() => dash.asked('GET /api/frames').length > n);
  delete dash.answers['GET /api/frames'];
  await until(() => !rows()[0].closest('.list').classList.contains('old'), 'an answer again');
});

test('CAN: without a profile the IDs still show', async () => {
  dash.answers['GET /api/signals'] = { status: 404, json: { error: 'The profile has no signal list.' } };
  await open(canPage, { catalog: { get: async () => ({ pg: 1, profile: { id: '' }, values: [] }) } });
  await until(() => rows().length > 1, 'frames');
  assert.equal(dash.requests.filter((r) => r.path.includes('mapping.json')).length, 0);
});

// Half of it would show a value without its correction, or an ID as unknown.
test('CAN: signals or corrections that do not arrive are an error, with a way to try again', async () => {
  for (const what of ['GET /api/signals', 'GET /api/profiles/file']) {
    dash.answers[what] = () => { throw new TypeError('fetch failed'); };
    await assert.rejects(open(canPage), /not reachable/, what);
    delete dash.answers[what];
  }
});

test('CAN: another profile on another phone, and the names follow', async () => {
  await open(canPage);
  const name = () => rowOf('0x300')?.querySelector('.fname').textContent;
  await until(() => name() && name() !== 'unknown', 'a name');
  const was = name();
  const signals = await (await fetch('/api/signals')).json();
  for (const m of signals.messages) if (m.id === 0x300) m.name = 'NEW_NAME';
  dash.answers['GET /api/signals'] = { json: signals };
  live.say({ pg: (await (await fetch('/api/catalog')).json()).pg });
  await wait(50);
  assert.equal(name(), was, 'the same profile: nothing is asked');
  dash.answers['GET /api/catalog'] = { json: { ...(await (await fetch('/api/catalog')).json()), pg: 77 } };
  live.say({ pg: 77 });
  await until(() => name() === 'NEW_NAME', 'the new name');
});

test('Network: nothing can be typed or sent twice while it is saved', async () => {
  dash.answers['GET /api/wifi'] = wifi({ sta: { enabled: true, networks: [{ ssid: 'Home', hasPassword: true }] } });
  const go = bench.hold('PUT /api/wifi');
  await open(networkPage);
  const form = await until(() => view.querySelectorAll('button').find((b) => b.textContent === 'Save'), 'a form');
  const inert = () => { for (let n = form; n; n = n.parentNode) if (n.inert) return true; return false; };
  assert.equal(inert(), false);
  form.click();
  await until(() => dash.asked('PUT /api/wifi').length === 1, 'the request');
  assert.equal(inert(), true);
  go();
  await until(() => !view.querySelectorAll('*').some((n) => n.inert), 'the end');
});

// ---- Network -------------------------------------------------------------------------------------

const wifi = (settings = {}, status = {}) => ({
  json: {
    settings: {
      ap: { ssid: 'MX5-Dash', mode: 'always', minutes: 10 }, sta: { enabled: false, networks: [] },
      hostname: 'mx5dash', ...settings,
    },
    status: {
      ap: { on: true, ssid: 'MX5-Dash', ip: '192.168.4.1', clients: 1, offInS: 0 },
      sta: { enabled: false, state: 'off', ssid: '', ip: '', rssi: 0, problem: '', retryInS: 0, waitsForPhones: false }, hostname: 'mx5dash', ...status,
    },
  },
});
const listOf = (...names) => ({ sta: { enabled: names.length > 0, networks: names.map((ssid) => ({ ssid, hasPassword: ssid !== 'Cafe' })) } });
const onNetwork = (ssid) => ({ sta: { enabled: true, ssid, state: 'connected', ip: '10.0.0.7', rssi: -60, problem: '', retryInS: 0 } });
const card = (title) => view.children.find((c) => c.querySelector('h2, summary').textContent === title);

test('Network: the state of both networks', async () => {
  await open(networkPage);
  assert.equal(canRow('You are on'), "The dashboard's own Wi-Fi");
  assert.equal(canRow('Dashboard Wi-Fi'), 'MX5-Dash (1 device on it)');
  assert.equal(canRow('Address'), 'http://192.168.4.1/  or  http://mx5dash.local/');
  assert.equal(canRow('Home network'), 'Not used');

  const sta = (extra) => ({ enabled: true, ssid: 'Home', ip: '10.0.0.7', rssi: -60, problem: '', retryInS: 0, state: 'connected', ...extra });
  dash.answers['GET /api/wifi'] = wifi({}, { sta: sta(), ap: { on: true, ssid: 'A', ip: '192.168.4.1', clients: 0, offInS: 61 } });
  await until(() => canRow('Turns off in') === '2 min (if nobody is connected)', 'the next look');
  assert.equal(canRow('Dashboard Wi-Fi'), 'A (no device on it)');
  assert.equal(canRow('Home network'), 'Connected: Home');
  assert.equal(canRow('Address there'), 'http://10.0.0.7/  or  http://mx5dash.local/');
  assert.equal(canRow('Signal'), 'Good (-60 dBm)');
  for (const [rssi, word] of [[-55, 'Excellent'], [-67, 'Good'], [-75, 'Fair'], [-76, 'Weak']]) {
    dash.answers['GET /api/wifi'] = wifi({}, { sta: sta({ rssi }) });
    await until(() => canRow('Signal') === `${word} (${rssi} dBm)`, word);
  }
  dash.answers['GET /api/wifi'] = wifi({}, { sta: sta({ state: 'waiting', problem: 'Not found.', retryInS: 24 }), ap: { on: false } });
  await until(() => view.textContent.includes('Not found. Next try in 24 s.'));
  assert.equal(canRow('Home network'), 'Not connected, trying again soon: Home');
  assert.equal(canRow('Dashboard Wi-Fi'), 'Off. To turn it on, switch the ignition off and on again.');
  dash.answers['GET /api/wifi'] = wifi({}, { sta: sta({ state: 'waiting', problem: 'Not found.', retryInS: 0, waitsForPhones: true }) });
  await until(() => view.textContent.includes("Not found. It tries again when no phone is on the dashboard's own Wi-Fi."));
  dash.answers['GET /api/wifi'] = wifi({}, { sta: sta({ state: 'searching', ssid: '' }) });
  await until(() => canRow('Home network') === 'Looking for your networks…');
  dash.answers['GET /api/wifi'] = { status: 500, json: { error: 'Busy.' } };
  await until(() => hasText(view, 'p', 'Busy.'));
});

test('Network: search, pick a network and save it', async () => {
  await open(networkPage);
  const home = card('Home network or hotspot');
  assert.equal(card('This page on your networks').hidden, true, 'only with a network');
  assert.ok(!home.querySelector('input'), 'no field before you ask for one');
  press(home, 'Add a network');
  press(home, 'Save and connect');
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
  press(home, 'Save and connect');
  await toasted('Saved. The dashboard connects to Home now.');
  assert.deepEqual(dash.asked('PUT /api/wifi')[0].body, { sta: { enabled: true, networks: [{ ssid: 'Home', password: 'hunter22' }] } });
  assert.deepEqual(dash.asked('POST /api/wifi/join')[0].body, { ssid: 'Home' });
  await until(() => canRow('Home network') === 'Connected: Home');
  assert.ok(hasText(home, 'div', 'Homein use'));
  assert.ok(!hasText(home, 'button', 'Connect'), 'it is on it');
  assert.deepEqual(home.querySelectorAll('input').map((i) => i.type), ['checkbox'], 'the form is closed');
  assert.equal(card('This page on your networks').hidden, false);

  // A second one: the first keeps its password.
  press(home, 'Add a network');
  enter(control(home, 'Network name'), "Phone's hotspot");
  enter(control(home, 'Password'), 'hotspot-pass');
  press(home, 'Save and connect');
  await until(() => canRow('Home network') === "Connected: Phone's hotspot");
  assert.deepEqual(dash.asked('PUT /api/wifi')[1].body.sta.networks, [{ ssid: 'Home' }, { ssid: "Phone's hotspot", password: 'hotspot-pass' }]);

  // Back to the first, and the same name again with another password.
  press(home, 'Connect');
  await toasted('The dashboard connects to Home now.');
  await until(() => canRow('Home network') === 'Connected: Home');
  press(home, 'Add a network');
  enter(control(home, 'Network name'), 'Home');
  enter(control(home, 'Password'), 'hunter23');
  press(home, 'Save and connect');
  await until(() => dash.asked('PUT /api/wifi').length === 3);
  assert.deepEqual(dash.asked('PUT /api/wifi')[2].body.sta.networks, [{ ssid: 'Home', password: 'hunter23' }, { ssid: "Phone's hotspot" }], 'in its place');

  // Off and on: the list stays.
  await until(() => byText(home, 'button', 'Add a network').hidden === false);
  control(home, 'Use a home network or hotspot').click();
  await toasted('The home network is no longer used.');
  await until(() => canRow('Home network') === 'Not used');
  control(home, 'Use a home network or hotspot').click();
  await toasted('The dashboard looks for your networks now.');
  await until(() => canRow('Home network') === 'Connected: Home');
});

test('Network: what was typed is not lost without a question', async () => {
  await open(networkPage);
  const home = card('Home network or hotspot');
  press(home, 'Add a network');
  assert.equal(await networkPage.canLeave(), true);
  enter(control(home, 'Network name'), 'Home');
  assert.equal(networkPage.isDirty(), true);
  const leaving = networkPage.canLeave();
  press(await bench.dialog(), 'Stay');
  assert.equal(await leaving, false);
  press(home, 'Cancel');
  assert.equal(networkPage.isDirty(), false);
});

test('Network: the list of networks', async () => {
  dash.answers['GET /api/wifi'] = wifi(listOf('Home', 'Cafe', 'Garage'), onNetwork('Home'));
  dash.answers['PUT /api/wifi'] = { json: { ok: true } };
  await open(networkPage);
  const home = card('Home network or hotspot');
  const note = byText(home, 'p', 'Three networks are saved. Remove one to add another.');
  assert.equal(note.hidden, false);
  assert.equal(byText(home, 'button', 'Add a network').hidden, true);
  assert.ok(hasText(home, 'div', 'Connected, good signal'));
  assert.ok(hasText(home, 'div', 'Saved, without a password'));
  const removeGarage = () => home.querySelectorAll('button').find((b) => b.getAttribute('aria-label') === 'Remove Garage').click();
  removeGarage();
  press(await bench.dialog(), 'Cancel');
  await wait(10);
  assert.equal(dash.asked('PUT /api/wifi').length, 0);
  removeGarage();
  const dialog = await bench.dialog();
  assert.ok(hasText(dialog, 'h2', 'Remove Garage?'));
  press(dialog, 'Remove');
  await toasted('Garage is removed.');
  assert.deepEqual(dash.asked('PUT /api/wifi')[0].body, { sta: { enabled: true, networks: [{ ssid: 'Home' }, { ssid: 'Cafe' }] } });

  // The last one: nothing left to join.
  dash.answers['GET /api/wifi'] = wifi(listOf('Home'), onNetwork('Home'));
  await until(() => !hasText(home, 'div', 'Garage'));
  assert.equal(note.hidden, true);
  press(home, 'Remove');
  press(await bench.dialog(), 'Remove');
  await until(() => dash.asked('PUT /api/wifi').length === 2);
  assert.deepEqual(dash.asked('PUT /api/wifi')[1].body, { sta: { enabled: false, networks: [] } });
});

// A wrong password, or one the router got later: the network stays on the list.
test('Network: another password for a saved network', async () => {
  dash.answers['GET /api/wifi'] = wifi(listOf('Home', 'Cafe', 'Garage'), {
    sta: { enabled: true, ssid: 'Garage', state: 'waiting', ip: '', rssi: 0, problem: 'The network refused the login 2 times. Check the password.', retryInS: 20 },
  });
  dash.answers['PUT /api/wifi'] = { json: { ok: true } };
  dash.answers['POST /api/wifi/join'] = { json: { ok: true } };
  await open(networkPage);
  const home = card('Home network or hotspot');
  const newPassword = (ssid) => home.querySelectorAll('button').find((b) => b.getAttribute('aria-label') === `New password for ${ssid}`).click();
  assert.equal(byText(home, 'button', 'Add a network').hidden, true, 'three are saved');
  newPassword('Garage');
  assert.ok(hasText(home, 'h3', 'New password for Garage'));
  assert.ok(!hasText(home, 'span', 'Network name'), 'the name stays');
  const field = control(home, 'Password');
  assert.equal(field.placeholder, 'Empty for an open network', 'as for a new one');
  press(home, 'Save and connect');
  const dialog = await bench.dialog();
  assert.ok(hasText(dialog, 'h2', 'Garage without a password?'));
  press(dialog, 'Cancel');
  await wait(10);
  assert.equal(dash.asked('PUT /api/wifi').length, 0);

  // The list is drawn again every few seconds; the form stays, with what was typed.
  enter(field, 'garage-pass');
  const looks = dash.asked('GET /api/wifi').length;
  await until(() => dash.asked('GET /api/wifi').length > looks + 1);
  assert.equal(control(home, 'Password'), field);
  assert.equal(field.value, 'garage-pass');

  press(home, 'Save and connect');
  await toasted('Saved. The dashboard connects to Garage now.');
  assert.deepEqual(dash.asked('PUT /api/wifi')[0].body, { sta: { enabled: true, networks: [{ ssid: 'Home' }, { ssid: 'Cafe' }, { ssid: 'Garage', password: 'garage-pass' }] } },
    'the others keep theirs, and the order stays');
  assert.deepEqual(dash.asked('POST /api/wifi/join')[0].body, { ssid: 'Garage' });
  assert.ok(!hasText(home, 'h3', 'New password for Garage'), 'the form is closed');

  // An open network gets one, or stays open without a question; Cancel; and a form for a network
  // that is no longer on the list closes.
  newPassword('Cafe');
  assert.ok(hasText(home, 'h3', 'New password for Cafe'));
  press(home, 'Save and connect');
  await until(() => dash.asked('PUT /api/wifi').length === 2);
  assert.deepEqual(dash.asked('PUT /api/wifi')[1].body.sta.networks[1], { ssid: 'Cafe', password: '' });
  newPassword('Cafe');
  press(home, 'Cancel');
  assert.ok(!hasText(home, 'h3', /^New password/));
  newPassword('Cafe');
  dash.answers['GET /api/wifi'] = wifi(listOf('Home', 'Garage'));
  await until(() => !hasText(home, 'h3', /^New password/), 'Cafe is gone');
  assert.equal(byText(home, 'button', 'Add a network').hidden, false);
  assert.equal(dash.asked('PUT /api/wifi').length, 2);
});

test('Network: a search that finds nothing, or fails', async () => {
  dash.answers['GET /api/wifi'] = wifi(listOf('Cafe'));
  dash.answers['POST /api/wifi/scan'] = { json: { ok: true } };
  dash.answers['GET /api/wifi/scan'] = { json: { running: false, networks: [] } };
  await open(networkPage);
  const home = card('Home network or hotspot');
  press(home, 'Add a network');
  press(home, 'Search for networks');
  await until(() => hasText(home, 'p', 'No networks found.'));
  dash.answers['GET /api/wifi/scan'] = { status: 500, json: { error: 'The radio is busy.' } };
  press(home, 'Search for networks');
  await toasted('The radio is busy.');
  assert.equal(byText(home, 'button', 'Search for networks').disabled, false);
  press(home, 'Cancel');
  assert.ok(!hasText(home, 'button', 'Search for networks'));
});

test('Network: open the page from the home network too', async () => {
  dash.answers['GET /api/wifi'] = wifi({ ...listOf('Home', 'Cafe'), page: { open: false, hasPassword: false } });
  dash.answers['PUT /api/wifi'] = { json: { ok: true } };
  await open(networkPage);
  const page = card('This page on your networks');
  const toggle = () => control(page, 'Open the page from these networks too');
  assert.equal(toggle().disabled, true, 'not with an open network on the list');
  assert.ok(hasText(page, 'div', /^Not while Cafe is on the list/));
  dash.answers['GET /api/wifi'] = wifi({ ...listOf('Home'), page: { open: false, hasPassword: false } });
  await until(() => !toggle().disabled);
  toggle().click();
  press(page, 'Save');
  assert.deepEqual(bench.toasts.at(-1), ['Choose a password for the page.', 'bad']);
  enter(control(page, 'Password for the page'), 'garage door');
  press(page, 'Save');
  await until(() => dash.asked('PUT /api/wifi').length === 1);
  assert.deepEqual(dash.asked('PUT /api/wifi')[0].body, { page: { open: true, password: 'garage door' } });

  dash.answers['GET /api/wifi'] = wifi({ ...listOf('Home'), page: { open: true, hasPassword: true } }, onNetwork('Home'));
  await until(() => hasText(view, 'dd', 'Open, with its password'));
  await until(() => toggle().checked);
  assert.equal(control(page, 'Password for the page').placeholder, 'Unchanged (saved)');
  press(page, 'Save');
  await until(() => dash.asked('PUT /api/wifi').length === 2);
  assert.deepEqual(dash.asked('PUT /api/wifi')[1].body, { page: { open: true } }, 'the saved password stays');
  toggle().click();
  press(page, 'Reset');
  assert.equal(toggle().checked, true);
  toggle().click();
  press(page, 'Save');
  await until(() => dash.asked('PUT /api/wifi').length === 3);
  assert.deepEqual(dash.asked('PUT /api/wifi')[2].body, { page: { open: false } });
});

// As a phone on the home network sees it, after logging in.
test('Network: log out every device, with the password as it is', async () => {
  dash.answers['GET /api/wifi'] = wifi({ ...listOf('Home'), page: { open: false, hasPassword: false } });
  dash.answers['POST /api/wifi/logout'] = { json: { ok: true } };
  await open(networkPage);
  const page = card('This page on your networks');
  assert.ok(!hasText(page, 'button', 'Log out every device'), 'without a password nobody is logged in');
  dash.answers['GET /api/wifi'] = wifi({ ...listOf('Home'), page: { open: true, hasPassword: true } });
  await until(() => hasText(page, 'button', 'Log out every device'));
  assert.ok(hasText(page, 'span', 'Lost a phone, or lent one? Every device has to log in again; the password stays.'));
  press(page, 'Log out every device');
  const dialog = await bench.dialog();
  assert.ok(hasText(dialog, 'h2', 'Log out every device?'));
  press(dialog, 'Cancel');
  await wait(10);
  assert.equal(dash.asked('POST /api/wifi/logout').length, 0);
  press(page, 'Log out every device');
  press(await bench.dialog(), 'Log out');
  await toasted('Every device is logged out.');
  assert.equal(dash.asked('POST /api/wifi/logout').length, 1);
  assert.equal(dash.asked('PUT /api/wifi').length, 0, 'nothing else changes');
});

async function openElsewhere(...names) {
  const answer = wifi({ ...listOf('Home', ...names), page: { open: true, hasPassword: true } }, onNetwork('Home'));
  answer.json.ownWifi = false;
  dash.answers['GET /api/wifi'] = answer;
  dash.answers['PUT /api/wifi'] = { json: { ok: true } };
  dash.answers['POST /api/wifi/join'] = { json: { ok: true } };
  await open(networkPage);
}

test('Network: from the home network to another one', async () => {
  await openElsewhere('Garage');
  const home = card('Home network or hotspot');
  const page = card('This page on your networks');
  assert.equal(canRow('You are on'), "Home, not the dashboard's own Wi-Fi");
  assert.ok(!hasText(page, 'span', /^Open the page from these networks too/), 'only on the own Wi-Fi');
  assert.ok(hasText(page, 'p', /connect to the dashboard's own Wi-Fi \(MX5-Dash\) and open http:\/\/192\.168\.4\.1\/\.$/));
  press(home, 'Connect');
  press(await bench.dialog(), 'Connect');
  await toasted('The dashboard connects to Garage now.');
  assert.deepEqual(dash.asked('POST /api/wifi/join')[0].body, { ssid: 'Garage' });

  // A network with its password only on the dashboard's own Wi-Fi: no Wi-Fi password crosses this one.
  const ownOnly = "To add a network or change a password, connect to the dashboard's own Wi-Fi (MX5-Dash) and open http://192.168.4.1/: no Wi-Fi password crosses this network.";
  assert.equal(byText(home, 'button', 'Add a network').hidden, true);
  assert.ok(!hasText(home, 'button', 'Password'), 'no other password either');
  assert.equal(byText(home, 'p', ownOnly).hidden, false);
  const answer = wifi({ ...listOf('Home', 'Garage', 'Cafe'), page: { open: true, hasPassword: true } }, onNetwork('Home'));
  answer.json.ownWifi = false;
  dash.answers['GET /api/wifi'] = answer;
  await until(() => hasText(home, 'div', 'Cafe'));
  assert.equal(byText(home, 'p', ownOnly).hidden, false, 'also with three saved');
  dash.answers['GET /api/wifi'] = { ...answer, json: { ...answer.json, settings: { ...answer.json.settings, ...listOf('Home', 'Garage') } } };
  await until(() => !hasText(home, 'div', 'Cafe'));

  const use = () => control(home, 'Use a home network or hotspot');
  use().click();
  let dialog = await bench.dialog();
  assert.ok(hasText(dialog, 'h2', 'Leave Home?'));
  press(dialog, 'Cancel');
  await until(() => use().checked, 'still on');
  use().click();
  press(await bench.dialog(), 'Leave');
  await until(() => dash.asked('PUT /api/wifi').length === 1);
  assert.deepEqual(dash.asked('PUT /api/wifi')[0].body, { sta: { enabled: false } });
});

test('Network: from the home network, the Wi-Fi of the dashboard is only shown', async () => {
  await openElsewhere();
  const ap = card('Dashboard Wi-Fi');
  assert.equal(ap.querySelectorAll('input').length, 0);
  assert.ok(!hasText(ap, 'button', 'Save'));
  assert.ok(hasText(ap, 'p', "Its name, password and the rest only change on that Wi-Fi: connect to the dashboard's own Wi-Fi (MX5-Dash) and open http://192.168.4.1/."));
  assert.ok(!hasText(view, 'button', 'Log out every device'), 'only on the own Wi-Fi');
  assert.deepEqual([...ap.querySelectorAll('dd')].map((d) => d.textContent), ['MX5-Dash', 'Always', 'mx5dash']);
});

test('Network: a new dashboard turns its Wi-Fi off after a while, and the page says how it comes back', async () => {
  await open(networkPage);  // the mock server as a new dashboard has it
  assert.equal(canRow('Turns off in'), '10 min (if nobody is connected)');
  const ap = card('Dashboard Wi-Fi');
  assert.equal(byText(ap, 'button', 'After start only').getAttribute('aria-pressed'), 'true');
  assert.equal(control(ap, 'Minutes after start').value, '10');
  const back = 'It stays on while a phone is connected, and for 10 minutes after the last one left. To get it back, switch the ignition off and on again.';
  assert.ok(byText(ap, 'label', /^Minutes after start/).textContent.includes(back));
  assert.ok(!ap.textContent.includes('console'));
});

test('Network: the Wi-Fi of the dashboard is off, seen from the home network', async () => {
  await openElsewhere();
  const answer = wifi({ ...listOf('Home'), page: { open: true, hasPassword: true }, ap: { ssid: 'MX5-Dash', mode: 'timeout', minutes: 10 } },
    { ...onNetwork('Home'), ap: { on: false, ssid: 'MX5-Dash', ip: '192.168.4.1', clients: 0, offInS: 0 } });
  answer.json.ownWifi = false;
  dash.answers['GET /api/wifi'] = answer;
  await until(() => canRow('Dashboard Wi-Fi') === 'Off. To turn it on, switch the ignition off and on again.');
  assert.ok(!hasText(view, 'dt', 'Turns off in'));
  const ap = card('Dashboard Wi-Fi');
  assert.equal(canRow('When is it on'), 'After start only, 10 min. To get it back, switch the ignition off and on again.');
  const first = "switch the ignition off and on again, connect to the dashboard's own Wi-Fi (MX5-Dash) and open http://192.168.4.1/";
  assert.ok(ap.textContent.includes(first));
  assert.ok(card('This page on your networks').textContent.includes(first));
});

test('Network: a field you are in is not drawn again, until you save', async () => {
  dash.answers['GET /api/wifi'] = wifi(listOf('Home'));
  dash.answers['PUT /api/wifi'] = { json: { ok: true } };
  await open(networkPage);
  const later = async () => {
    const looks = dash.asked('GET /api/wifi').length;
    await until(() => dash.asked('GET /api/wifi').length > looks + 1);
  };
  const ap = card('Dashboard Wi-Fi');
  const name = control(ap, 'Network name');
  name.focus();
  await later();
  assert.equal(control(ap, 'Network name'), name);
  press(ap, 'Save');
  await until(() => control(ap, 'Network name') !== name, 'what was saved');

  // Also without the cursor in it: nothing is drawn again until the settings are different.
  const now = control(ap, 'Network name');
  document.activeElement.blur();
  await later();
  assert.equal(control(ap, 'Network name'), now);
  const answer = wifi(listOf('Home'));
  answer.json.settings.ap.ssid = 'Other name';
  dash.answers['GET /api/wifi'] = answer;
  await until(() => control(ap, 'Network name').value === 'Other name');

  // The form for another network stays too, while the list beside it goes on.
  const home = card('Home network or hotspot');
  press(home, 'Add a network');
  const other = control(home, 'Network name');
  enter(other, 'Gar');
  dash.answers['GET /api/wifi'] = wifi(listOf('Home'), onNetwork('Home'));
  await until(() => hasText(home, 'div', 'Homein use'));
  await later();
  assert.equal(control(home, 'Network name'), other);
  assert.equal(other.value, 'Gar');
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
