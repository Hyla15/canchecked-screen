// The card "Backup" on the Update tab (web/js/pages/backup_card.js) against the mock server: back
// up, change, put back, and everything is as it was; a file that is no good changes nothing.

import assert from 'node:assert/strict';
import { resolveObjectURL } from 'node:buffer';
import { readFileSync } from 'node:fs';
import { afterEach, beforeEach, test } from 'node:test';

import { byText, hasText, press, until } from './fake_browser.mjs';
import { pageBench, startDashboard } from './mock_dashboard.mjs';
import * as update from '../../web/js/pages/update.js';

const JSON_TYPE = { 'Content-Type': 'application/json' };

let dash;
let bench;
let saved;  // the files the page gave the user: { name, text }

// The dashboard itself, past the page.
const call = async (method, path, body) => (await dash.real(dash.base + path, {
  method, headers: JSON_TYPE, ...(body === undefined ? {} : { body: JSON.stringify(body) }),
})).json();

beforeEach(async () => {
  dash = await startDashboard();
  bench = pageBench(dash);
  saved = [];
  // A download: the link is clicked with the file behind it.
  document.addEventListener('click', (e) => {
    if (e.target.download) saved.push({ name: e.target.download, blob: resolveObjectURL(e.target.href) });
  }, true);
});
afterEach(async () => {
  await bench.close();
  dash.stop();
});

const card = () => bench.view.children.find((c) => c.querySelector('h2')?.textContent === 'Backup');
const idle = () => until(() => !card().querySelector('.banner-info') && !byText(card(), 'button', 'Save a backup').disabled, 'the card to finish');
const changes = () => dash.requests.filter((r) => r.method !== 'GET' && !r.path.startsWith('/api/preview'));

async function saveBackup() {
  press(card(), 'Save a backup');
  const file = await until(() => saved.at(-1), 'the file');
  await idle();
  return { name: file.name, text: await file.blob.text() };
}

// Chooses `text` as the file to put back.
async function choose(text) {
  press(card(), 'Put a backup back');
  const input = await until(() => document.body.querySelectorAll('input').find((i) => i.type === 'file' && i.accept.startsWith('.json')), 'the file dialog');
  input.files = [new File([text], 'x.backup.json')];
  input.fire('change');
}

// Everything a backup holds, as the dashboard has it now.
async function everything() {
  const list = await call('GET', '/api/profiles');
  const files = {};
  for (const p of list.profiles) {
    for (const name of ['profile.json', 'mapping.json', 'signals.json', 'source.dbc']) {
      const res = await dash.real(`${dash.base}/api/profiles/file?id=${p.id}&name=${name}`);
      files[`${p.id}/${name}`] = res.ok ? Buffer.from(await res.arrayBuffer()).toString('base64') : null;
    }
  }
  const json = (text) => JSON.parse(Buffer.from(text, 'base64').toString('utf8'));
  for (const name of Object.keys(files)) if (name.endsWith('.json')) files[name] = json(files[name]);
  const { brightness, rotation } = await call('GET', '/api/device');
  return { active: list.active, files, screen: (await call('GET', '/api/screen')).config, brightness, rotation };
}

test('back up, change everything, put it back: as it was', async () => {
  const screen = (await call('GET', '/api/screen')).config;
  screen.values[1].alerts = [{ when: 'above', limit: 110, style: 'flash' }];
  screen.pages[1].styles = ['gauge'];
  // The cold engine, the page rules, a difference, and a page that came from a file.
  screen.coldEngine = { enabled: true, key: 'clt', below: 60, rpm: 3500, color: '#378ADD' };
  screen.differences = [{ id: 1, a: 'oil_temp', b: 'clt' }];
  screen.pageRules = [{ key: 'diff1', when: 'above', limit: 20, forMs: 2000, page: 1 }];
  screen.values.push({ key: 'diff1', auto: false });
  screen.pages[1].theme = { background: '#101010', value: '#FFEE00', label: '#808080', unit: '#BDBDBD', bar: '#9C9C9C', needle: '#FF4A1C' };
  screen.pages[1].gaugeLook = { design: 'limit' };
  await call('PUT', '/api/screen', screen);
  await call('PUT', '/api/device', { brightness: 77, rotation: 3 });
  await call('POST', '/api/profiles/active', { id: 'haltech' });
  const before = await everything();
  for (const field of ['coldEngine', 'differences', 'pageRules', 'pages', 'values']) assert.deepEqual(before.screen[field], screen[field]);

  await bench.open(update);
  const file = await saveBackup();
  assert.match(file.name, /^dashboard-\d{4}-\d\d-\d\d\.backup\.json$/);
  await bench.toasted('Saved as a file.');
  assert.deepEqual(changes(), [], 'a backup changes nothing');
  assert.ok(!/password|MX5-Dash/i.test(file.text), 'nothing of the Wi-Fi in it');

  await call('PUT', '/api/screen', { ...screen, values: [{ key: 'rpm' }], pages: [{ layout: 'grid6' }], pixelShift: false });
  await call('PUT', '/api/device', { brightness: 10, rotation: 0 });
  await call('POST', '/api/profiles/active', { id: 'me442' });
  await call('DELETE', '/api/profiles?id=haltech');
  const other = { ...before.files['me442/profile.json'], name: 'Changed' };
  const put = (id, name, body) => call('PUT', `/api/profiles/file?id=${id}&name=${name}`, body);
  await put('me442', 'profile.json', other);
  await call('POST', '/api/profiles/commit', { id: 'me442', files: ['profile.json'] });
  // One that the backup does not know.
  await put('newer', 'profile.json', { schema: 1, id: 'newer', name: 'Newer' });
  await put('newer', 'mapping.json', { schema: 1, channels: {} });
  await put('newer', 'signals.json', { schema: 1, messages: [] });
  await call('POST', '/api/profiles/commit', { id: 'newer', files: ['profile.json', 'mapping.json', 'signals.json'] });

  await choose(file.text);
  const q = await bench.dialog();
  for (const text of [/^Replaced: "ME442 .*", "ECUMaster EMU Black.*"\.$/, /^Added: "Haltech.*"\.$/, 'Not in the backup, so kept as they are: "Newer".']) {
    assert.ok(hasText(q, 'li', text), `${text}: ${q.textContent}`);
  }
  assert.deepEqual(changes(), [], 'nothing before the answer');
  press(q, 'Put it back');
  await until(() => hasText(card(), 'strong', 'The backup is back'));
  const after = await everything();
  for (const name of Object.keys(after.files)) if (name.startsWith('newer/')) delete after.files[name];
  assert.deepEqual(after, before);
  assert.equal(card().querySelector('.banner').textContent, 'The backup is back', 'nothing to note');
});

test('a file that is no good changes nothing', async () => {
  await bench.open(update);
  const { text } = await saveBackup();
  const refused = async (bad, why) => {
    bench.toasts.length = 0;
    await choose(bad);
    await bench.toasted(`Nothing was changed. ${why}`);
  };
  await refused(text.slice(0, -100), 'This is not a backup, or only a part of one');
  const doc = JSON.parse(text);
  doc.profiles.at(-1).dbc.base64 = `AAAA${doc.profiles.at(-1).dbc.base64.slice(4)}`;
  await refused(JSON.stringify(doc), 'The backup is damaged');
  // The dashboard itself looks at the screen settings as well.
  dash.answers['POST /api/preview'] = { status: 400, json: { error: 'display.json needs at least one page' } };
  await refused(text, 'display.json needs at least one page');
  delete dash.answers['POST /api/preview'];

  await choose(text);
  press(await bench.dialog(), 'Cancel');
  press(card(), 'Put a backup back');  // and no file chosen
  (await until(() => document.body.querySelectorAll('input').find((i) => i.type === 'file' && i.accept.startsWith('.json')))).fire('cancel');
  assert.deepEqual(changes(), []);
});

test('the connection drops halfway: it says where, and the same file finishes it', async () => {
  await bench.open(update);
  const { text } = await saveBackup();
  dash.answers['POST /api/profiles/active'] = { status: 500, json: { error: 'Out of reach.' } };
  await choose(text);
  press(await bench.dialog(), 'Put it back');
  await until(() => hasText(card(), 'strong', 'Stopped at the active profile'));
  assert.ok(hasText(card(), 'div', 'Out of reach.'));
  assert.equal(dash.asked('PUT /api/screen').length, 0);
  delete dash.answers['POST /api/profiles/active'];
  await idle();
  await choose(text);
  press(await bench.dialog(), 'Put it back');
  await until(() => hasText(card(), 'strong', 'The backup is back'));
});

test('putting back is not stopped or forgotten when another tab is opened', async () => {
  await bench.open(update);
  const { text } = await saveBackup();
  assert.equal(update.isDirty(), false);
  let go;
  dash.answers['POST /api/profiles/active'] = () => new Promise((resolve) => { go = () => resolve({ json: { ok: true } }); });
  dash.answers['PUT /api/screen'] = { status: 500, json: { error: 'Out of reach.' } };
  await choose(text);
  assert.equal(update.isDirty(), false, 'nothing is changed before the answer');
  press(await bench.dialog(), 'Put it back');
  await until(() => go, 'the profile to be used');
  assert.equal(update.isDirty(), true, 'a reload is asked about');
  let leaving = update.canLeave();
  press(await bench.dialog(), 'Stay');
  assert.equal(await leaving, false);
  leaving = update.canLeave();
  press(await bench.dialog(), 'Leave');
  assert.equal(await leaving, true);
  bench.leave();
  for (const c of [...bench.view.children]) c.remove();
  go();
  await bench.toasted('Stopped at the screen settings. Out of reach.');
  assert.equal(update.isDirty(), false);
});

test('what the dashboard noted, and pictures it does not have', async () => {
  const screen = (await call('GET', '/api/screen')).config;
  screen.pages[0].background = { type: 'picture', file: '2' };
  screen.startup = { animation: 'custom', seconds: 3 };
  await call('PUT', '/api/screen', screen);
  await bench.open(update);
  const { text } = await saveBackup();
  dash.answers['PUT /api/screen'] = { json: { ok: true, warnings: ['Page 2: an unknown layout.'] } };
  await choose(text);
  press(await bench.dialog(), 'Put it back');
  await until(() => hasText(card(), 'strong', 'The backup is back'));
  assert.ok(hasText(card(), 'div', /^A page shows a picture or GIF that is not on this dashboard\./));
  assert.ok(hasText(card(), 'div', /^Your own startup picture is not in a backup\./));
  assert.ok(hasText(card(), 'div', 'Page 2: an unknown layout.'));
});

test('a damaged profile is left out, unless it is the one in use', async () => {
  const list = await call('GET', '/api/profiles');
  const damage = (id) => ({ json: { ...list, profiles: list.profiles.map((p) => (p.id === id ? { ...p, problem: 'Its profile.json is missing.' } : p)) } });
  await bench.open(update);
  dash.answers['GET /api/profiles'] = damage('haltech');
  const { text } = await saveBackup();
  await bench.toasted('Saved, without "Haltech');
  assert.deepEqual(JSON.parse(text).profiles.map((p) => p.profile.id), list.profiles.map((p) => p.id).filter((id) => id !== 'haltech'));
  dash.answers['GET /api/profiles'] = damage(list.active);
  press(card(), 'Save a backup');
  await bench.toasted('No backup: the profile in use is damaged.');
  assert.equal(saved.length, 1);
});

test('no backup of the standard pages, while the dashboard cannot read those of the user', async () => {
  const info = await call('GET', '/api/info');
  await bench.open(update);
  const before = saved.length;
  dash.answers['GET /api/info'] = { json: { ...info, device: { ...info.device, screenUnread: true } } };
  press(card(), 'Save a backup');
  await bench.toasted('No backup: the dashboard cannot read your pages and alerts now.');
  assert.equal(saved.length, before);
});

test('no update while a backup is put back, and the other way round', async () => {
  await bench.open(update);
  const [, , online, install, backup, device] = bench.view.children;
  const { text } = await saveBackup();
  let go;
  dash.answers['POST /api/profiles/active'] = () => new Promise((resolve) => { go = () => resolve({ json: { ok: true } }); });
  await choose(text);
  press(await bench.dialog(), 'Put it back');
  await until(() => go, 'the switch of the profile');
  assert.ok(online.inert && install.inert && device.inert && !backup.inert);
  assert.equal(byText(card(), 'button', 'Put a backup back').disabled, true);
  go();
  await until(() => hasText(card(), 'strong', 'The backup is back'));
  assert.ok(!online.inert && !install.inert && !device.inert);

  const state = await call('GET', '/api/update');
  dash.answers['GET /api/update'] = { json: { ...state, online: { internet: true, state: 'downloading', received: 1, total: 2, latest: { version: '0.9.0' } } } };
  await until(() => backup.inert, 'the update on the dashboard to be seen');
});

test('the documentation names every field of the file', async () => {
  await bench.open(update);
  const doc = JSON.parse((await saveBackup()).text);
  const schema = readFileSync(new URL('../../docs/profile-schema.md', import.meta.url), 'utf8');
  const part = schema.slice(schema.indexOf('### Backup file'));
  for (const key of Object.keys(doc)) assert.ok(part.includes(`"${key}"`), key);
});
