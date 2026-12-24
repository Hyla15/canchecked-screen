// The Logs tab's logs (web/js/pages/logs_card.js, log_view.js, log_settings_card.js) against the mock server.

import assert from 'node:assert/strict';
import { after, afterEach, before, beforeEach, test } from 'node:test';

import { byText, control, enter, hasText, press, until, wait } from './fake_browser.mjs';
import { pageBench, startDashboard } from './mock_dashboard.mjs';
import { logEncoder, logFileStart, readLog } from '../../web/js/model/log_file.js';
import { createLogView } from '../../web/js/pages/log_view.js';
import * as logs from '../../web/js/pages/logs.js';

let dash;
let bench;
let view;
let original;
let saved;  // [name, bytes] of what the page gave to the browser
const JSON_TYPE = { 'Content-Type': 'application/json' };
const ask = (method, path, body) => dash.real(`${dash.base}${path}`, { method, headers: method === 'GET' ? {} : JSON_TYPE, body: body && JSON.stringify(body) });
const status = async () => (await ask('GET', '/api/logs')).json();
const config = async () => (await (await ask('GET', '/api/screen')).json()).config;
const row = (id) => view.querySelector(`[data-log="${id}"]`);
const settings = () => view.querySelectorAll('details.card').find((d) => hasText(d, 'h2', 'What is logged'));

before(async () => {
  dash = await startDashboard();
  original = await config();
  await ask('POST', '/api/demo', { on: false });
});
after(() => dash.stop());
beforeEach(async () => {
  await ask('PUT', '/api/screen', original);
  bench = pageBench(dash);
  ({ view } = bench);
  saved = [];
  URL.createObjectURL = (blob) => { saved.push(blob); return 'blob:x'; };
  URL.revokeObjectURL = () => {};
});
afterEach(() => bench.close());

async function openLog(id) {
  await bench.open(logs);
  await until(() => row(id), 'the list');
  press(row(id), 'View');
  return until(() => view.querySelector('.log-chart'), 'the graph');
}

test('the list: which logs there are, what can be done with them, and which goes first', async () => {
  await bench.open(logs);
  await until(() => row(4), 'the list');
  assert.match(row(4).textContent, /Recorded · 4:00 · \d+ KB.*goes first when there is no room/);
  assert.ok(!hasText(row(4), 'button', 'Save'), 'it is kept already');
  assert.ok(hasText(row(2), 'b', 'Log 2'));
  assert.match(row(2).textContent, /^Log 2Automatic · 3:57 · \d+ KBView/, 'nothing about when: the dashboard does not know');
  const now = (await until(async () => (await status()).logs.find((l) => l.running), 'the drive of now')).id;
  await until(() => /this drive · goes on now/.test(row(now)?.textContent), 'the log of this drive');
  assert.ok(!row(3).textContent.includes('this drive'));
  assert.match(view.textContent, /Recorded and saved: \d+ KB of 4\.00 MB, and 1 of at most 50 logs\. When it is full, log 4 goes first/);
});

test('recording and a mark, on the page', async () => {
  await bench.open(logs);
  await until(() => !byText(view, 'button', 'Set a mark').disabled, 'a drive');
  press(view, 'Set a mark');
  await bench.toasted('Mark set');
  press(view, 'Start recording');
  await until(() => hasText(view, 'button', 'Stop recording'), 'the recording');
  const { id } = await until(async () => (await status()).logs.find((l) => l.recording), 'the log');
  await until(() => row(id)?.querySelector('.rec-dot'), 'the red dot');
  press(view, 'Stop recording');  // the second of two quick taps
  await wait(100);
  assert.equal((await status()).logs.find((l) => l.recording)?.id, id, 'it goes on');
  await wait(700);
  press(view, 'Stop recording');
  await until(() => hasText(view, 'button', 'Start recording'), 'the end');
  const done = (await status()).logs.find((l) => l.id === id);
  assert.equal(done.kind, 'recorded');
  assert.ok(!done.recording);
  // The mark is in the log of this drive.
  const drive = (await status()).logs.find((l) => l.running);
  const log = readLog(new Uint8Array(await (await ask('GET', `/api/logs/${drive.id}`)).arrayBuffer()));
  assert.deepEqual(log.marks.map((m) => m.kind), ['hand']);
});

test('keeping an automatic log, and removing one after a question', async () => {
  await bench.open(logs);
  await until(() => row(1), 'the list');
  const twice = byText(row(1), 'button', 'Save');
  twice.click();
  twice.click();
  await bench.toasted('Saved: a new drive does not replace it');
  assert.equal(dash.asked('POST /api/logs/1/save').length, 1, 'the second of two quick taps');
  await until(() => /^.*Saved ·/.test(row(1).textContent), 'the new kind');
  assert.equal((await status()).logs.find((l) => l.id === 1).kind, 'saved');
  press(row(1), 'Remove…');
  press(await bench.dialog(), 'Cancel');
  assert.equal(dash.asked('DELETE /api/logs/1').length, 0);
  press(row(1), 'Remove…');
  const dialog = await bench.dialog();
  assert.match(dialog.textContent, /cannot be undone/);
  press(dialog, 'Remove');
  await until(() => !row(1), 'it to go');
  assert.ok(!(await status()).logs.some((l) => l.id === 1));
});

test('a download: the file itself, and CSV made in the browser', async () => {
  await bench.open(logs);
  await until(() => row(4), 'the list');
  const get = async (what) => {
    const n = saved.length;
    press(row(4), 'Download…');
    byText(await bench.dialog(), 'b', what).parentNode.click();
    return new Uint8Array(await (await until(() => saved[n], 'the file')).arrayBuffer());
  };
  const file = readLog(await get('The log itself'));
  assert.equal(file.info.id, 4);
  assert.equal(file.times.length, 2401);
  const plain = new TextDecoder().decode(await get('CSV')).split('\r\n');
  assert.equal(plain.length, 2403);
  assert.match(plain[0], /Time \(s\),RPM,/);
  assert.match(plain[1], /^0\.00,\d+\.\d,/);
});

test('the graph: four values to begin with, others to choose, and each keeps its colour', async () => {
  const chart = await openLog(3);
  assert.equal(chart.querySelectorAll('.log-line').length, 4);
  assert.deepEqual(view.querySelectorAll('.log-name').map((t) => t.textContent), ['RPM', 'TPS (%)', 'AFR', 'MAP (kPa)']);
  const colors = () => Object.fromEntries(view.querySelectorAll('.log-row').map((r) => [r.querySelector('.grow').textContent, r.querySelector('.log-key').style.background]));
  const before = colors();
  const pick = (label) => {
    const box = view.querySelector('.log-values').querySelectorAll('label').find((l) => l.textContent.startsWith(label)).querySelector('input');
    box.checked = !box.checked;
    box.fire('change');
  };
  pick('TPS');
  pick('CLT');
  const now = colors();
  assert.deepEqual(Object.keys(now), ['RPM', 'AFR', 'MAP (kPa)', 'CLT (°C)']);
  assert.equal(now.AFR, before.AFR);
  assert.equal(now['CLT (°C)'], before['TPS (%)'], 'the colour that came free');
  press(view, 'Together');
  assert.equal(view.querySelectorAll('.log-line').length, 4);
  assert.match(view.textContent, /Each line has its own scale/);
});

test('zooming, moving and the line with the numbers', async () => {
  const chart = await openLog(3);
  const place = () => view.querySelector('[aria-live="polite"]').textContent;
  assert.equal(place(), '0:00 – 14:57');
  control(view, 'Zoom in').click();
  await until(() => place() === '3:44 – 11:13', 'half of it');
  // A tap puts the line there; a finger that moves takes the graph along.
  const finger = (type, x, id = 1) => chart.fire(type, { pointerId: id, pointerType: 'touch', clientX: x, clientY: 10 });
  finger('pointerdown', 233);
  finger('pointerup', 233);
  await until(() => place().startsWith('At 7:28.'), 'the line');
  assert.ok(view.querySelectorAll('.log-row b').every((b) => /^\d/.test(b.textContent)));
  finger('pointerdown', 233);
  finger('pointermove', 699);
  finger('pointerup', 699);
  await until(() => place().includes('of 0:00 – 7:29'), 'the beginning');
  // Two fingers: twice as far apart is twice as close.
  finger('pointerdown', 183, 1);
  finger('pointerdown', 283, 2);
  finger('pointermove', 133, 1);
  finger('pointermove', 333, 2);
  finger('pointerup', 133, 1);
  finger('pointerup', 333, 2);
  await until(() => place().includes('of 1:52 – 5:36'), 'closer');
  press(view, 'All');
  await until(() => place().includes('of 0:00 – 14:57'), 'all of it');
});

test('a mark in the list goes to its place', async () => {
  await openLog(3);
  assert.equal(view.querySelectorAll('.log-mark').length, 2);
  press(view, /^6:09 Oil P: LOW$/);
  assert.match(view.querySelector('[aria-live="polite"]').textContent, /^At 6:09\.3, of 5:54 – 6:24$/);
  press(view, '‹ All logs');
  await until(() => row(3), 'the list again');
});

test('the Back of a phone goes from a log to the list', async () => {
  location.hash = '#/logs';
  await openLog(3);
  assert.equal(location.hash, '#/logs?log');
  history.back();
  await until(() => row(3), 'the list');
  assert.equal(location.hash, '#/logs');
  press(row(3), 'View');
  await until(() => view.querySelector('.log-chart'), 'the graph');
  press(view, '‹ All logs');
  await until(() => row(3), 'the list again');
  assert.equal(location.hash, '#/logs', 'and Back does not open it once more');
});

test('a log that comes when another tab is open stays away from it', async () => {
  await bench.open(logs);
  await until(() => row(3), 'the list');
  const go = bench.hold('GET /api/logs/3');
  press(row(3), 'View');
  assert.ok(hasText(row(3), 'button', 'Reading…'));
  bench.leave();
  view.textContent = 'Another tab';
  go();
  await dash.quiet();
  await wait(50);
  assert.equal(view.textContent, 'Another tab');
  assert.notEqual(location.hash, '#/logs?log');
});

test('while a log is fetched its button says so', async () => {
  await bench.open(logs);
  await until(() => row(3), 'the list');
  const go = bench.hold('GET /api/logs/3');
  press(row(3), 'Download…');
  (await bench.dialog()).querySelector('button.choice').click();
  await until(() => hasText(row(3), 'button', 'Reading…'), 'the button');
  assert.ok(view.querySelectorAll('button').filter((b) => b.textContent === 'Download…').every((b) => b.disabled), 'one at a time');
  go();
  await until(() => saved.length === 1, 'the file');
  assert.ok(!hasText(view, 'button', 'Reading…'));
});

test('+ zooms to the line, but not to one that was left behind', async () => {
  const chart = await openLog(3);
  const about = () => view.querySelector('[aria-live="polite"]').textContent;
  const range = () => /of (\d+):(\d+)[\d.]* – (\d+):(\d+)/.exec(about()).slice(1).map(Number);
  press(view, /^6:09 Oil P: LOW$/);
  const drag = (dx) => {
    chart.fire('pointerdown', { clientX: 200, pointerId: 1 });
    chart.fire('pointermove', { clientX: 200 + dx, pointerId: 1 });
    chart.fire('pointerup', { clientX: 200 + dx, pointerId: 1 });
  };
  for (let i = 0; i < 4; i++) drag(300);  // back in time, away from the line
  await until(() => about() && !about().includes('5:54'), 'another part');
  const [a, b, c, d] = range();
  assert.ok(c * 60 + d < 6 * 60 + 9, about());
  press(view, '+');
  await until(() => range().join() !== [a, b, c, d].join(), 'the zoom');
  const [e, f, g, k] = range();
  assert.ok(e * 60 + f >= a * 60 + b && g * 60 + k <= c * 60 + d, about());
});

test('a long name in the log of somebody else is cut', async () => {
  const bytes = new Uint8Array(await (await ask('GET', '/api/logs/3')).arrayBuffer());
  const log = readLog(bytes);
  log.values[0].label = 'x'.repeat(200);
  const shown = createLogView({
    log, about: { title: 'A file' }, showOf: (v) => ({ label: v.label, unit: '', decimals: 1, shown: (x) => x }), screen: null, toast() {}, back() {}, save() {},
  });
  view.append(shown.el);
  shown.measure();
  const names = shown.el.querySelectorAll('.log-name').map((n) => n.textContent);
  assert.ok(names[0].endsWith('…') && names.every((n) => n.length < 150), names.join(' / '));
  shown.leave();
});

test('a difference that was one of something else then keeps the unit of the log', async () => {
  const e = logEncoder();
  e.head({ everyMs: 100, profile: 'Test', values: [{ key: 'diff1', label: 'Boost', unit: 'kPa', decimals: 0 }, { key: 'clt', label: 'CLT', unit: '°C', decimals: 0 }] });
  for (let i = 0; i < 30; i++) e.sample(i * 100, [50, 100]);
  const file = Uint8Array.from([...logFileStart({ id: 3, kind: 'saved', from: 0, to: 0 }), ...e.take()]);
  dash.answers['GET /api/logs/3'] = { bytes: file };
  await ask('PUT', '/api/screen', { ...original, units: { temperature: 'degF' }, differences: [{ id: 1, a: 'clt', b: 'iat' }] });
  await openLog(3);
  const names = view.querySelectorAll('.log-name').map((t) => t.textContent);
  assert.deepEqual(names, ['Boost (kPa)', 'CLT (°F)']);
});

test('the maps are not asked for while a log is shown', async () => {
  await openLog(3);
  await dash.quiet();
  dash.requests.length = 0;
  await wait(1200);  // three times as long as between two looks
  assert.equal(dash.asked('GET /api/maps').length, 0);
});

test('the correction map of a log, and a gap that shows', async () => {
  await openLog(2);
  assert.ok(view.querySelector('.log-gap'), 'the part that was not written');
  assert.match(view.textContent, /For 4\.0 s the dashboard could not keep up/);
  view.querySelectorAll('details.card').find((d) => hasText(d, 'h2', 'Correction map of this log')).open = true;
  const table = await until(() => view.querySelector('.map-table'), 'the map');
  assert.equal(table.querySelectorAll('tr').length, 17);
  assert.ok(table.querySelectorAll('td b').length > 20);
  assert.match(view.textContent, /No page has a map, so this is with the usual points and rules/);
});

test('what is logged is saved by itself, and a draft of the Display tab does not bring the old back', async () => {
  sessionStorage.setItem('draft.display', JSON.stringify({ base: original, draft: { ...original, brightness: 3 }, selected: 0 }));
  await bench.open(logs);
  press(settings(), '30');
  await bench.toasted('Saved');
  assert.equal((await config()).log.minutes, 30);
  const draft = JSON.parse(sessionStorage.getItem('draft.display'));
  assert.equal(draft.draft.log.minutes, 30);
  assert.equal(draft.draft.brightness, 3);
  enter(control(settings(), 'Times a second'), 20);
  await until(async () => (await config()).log.rate === 20, 'the rate');
  press(settings(), 'Choose');
  await until(async () => (await config()).log.values?.length > 5, 'values of its own');
  const box = settings().querySelector('.log-values').querySelectorAll('label').find((l) => l.textContent.startsWith('G lat')).querySelector('input');
  box.checked = true;
  box.fire('change');
  await until(async () => (await config()).log.values.includes('g_lat'), 'the G-force');
  assert.equal((await config()).pages.length, original.pages.length);
});

test('a file that is no log says so', async () => {
  await bench.open(logs);
  await until(() => row(4), 'the list');
  const choose = async (file) => {
    press(view, 'Open a log file…');
    const input = document.body.querySelectorAll('input').find((i) => i.type === 'file');
    input.files = [file];
    input.fire('change');
  };
  await choose({ name: 'x.mxlog', size: 5, arrayBuffer: async () => new TextEncoder().encode('hello').buffer });
  await bench.toasted('This is not a log of a dashboard');
  await choose({ name: 'x.mxlog', size: 1e9, arrayBuffer: async () => { throw new Error('read'); } });
  await bench.toasted('This file is too large');
  const bytes = await (await ask('GET', '/api/logs/2')).arrayBuffer();
  await choose({ name: 'My <b>log</b>.mxlog', size: bytes.byteLength, arrayBuffer: async () => bytes });
  await until(() => view.querySelector('.log-chart'), 'the graph');
  assert.ok(hasText(view, 'h2', 'My <b>log</b>.mxlog'), 'its name as a text');
  press(view, 'Download…');
  byText(await bench.dialog(), 'b', 'The log itself').parentNode.click();
  assert.equal((await until(() => saved[0], 'the file')).size, bytes.byteLength);
});
