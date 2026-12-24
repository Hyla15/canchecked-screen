// "Save as a file" and "Open a page from a file" on the Display tab (web/js/pages/display_share.js) against the
// mock server: a page goes to a dashboard with another profile, nothing that is there changes, and
// what cannot be opened says why.

import assert from 'node:assert/strict';
import { resolveObjectURL } from 'node:buffer';
import { after, afterEach, before, beforeEach, test } from 'node:test';

import { byText, control, enter, hasText, press, until, wait } from './fake_browser.mjs';
import { pageBench, startDashboard } from './mock_dashboard.mjs';
import * as display from '../../web/js/pages/display.js';
import { encodeAnimation } from '../../web/js/model/boot_anim.js';

const JSON_TYPE = { 'Content-Type': 'application/json' };
const BYTES = { 'Content-Type': 'application/octet-stream' };
const anim = (color, size = 8, frames = 1) => encodeAnimation({ width: size, height: size, frameMs: 100, frames: Array.from({ length: frames }, () => new Uint16Array(size * size).fill(color)) });

let dash;
let bench;
let view;
let original;
let downloads;
before(async () => {
  dash = await startDashboard({ options: ['--ecu=emu'] });
  original = (await call('GET', '/api/screen')).config;
});
after(() => dash.stop());
beforeEach(async () => {
  await call('PUT', '/api/screen', original);
  for (const f of (await call('GET', '/api/background')).files) await call('DELETE', `/api/background/${f.id}`);
  bench = pageBench(dash);
  ({ view } = bench);
  downloads = [];
  document.addEventListener('click', (e) => {
    if (e.target.download) downloads.push({ name: e.target.download, blob: resolveObjectURL(e.target.href) });
  }, true);
  dash.requests.length = 0;
});
afterEach(() => bench.close());

// The dashboard itself, past the page.
async function call(method, path, body) {
  const bytes = body instanceof Uint8Array;
  const res = await dash.real(dash.base + path, { method, headers: bytes ? BYTES : JSON_TYPE, ...(body === undefined ? {} : { body: bytes ? body : JSON.stringify(body) }) });
  const json = await res.json();
  assert.ok(res.ok, `${method} ${path}: ${json.error}`);
  return json;
}
const files = async () => (await call('GET', '/api/background')).files.map((f) => f.id).sort();
const savebar = () => document.body.querySelector('.savebar');
const draft = () => JSON.parse(sessionStorage.getItem('draft.display')).draft;
const toast = () => bench.toasts.at(-1);
const dialogText = (box) => box.textContent;

async function open() {
  await bench.open(display);
  await until(() => hasText(view, 'button', 'Open a page from a file…'), 'the page');
}
async function choose(text) {
  press(view, 'Open a page from a file…');
  const input = await until(() => document.body.querySelectorAll('input').find((i) => i.type === 'file' && i.accept.startsWith('.json')), 'the file dialog');
  input.files = [new File([text], 'x.page.json')];
  input.fire('change');
}
async function saveAsFile() {
  const button = press(view, 'Save as a file');
  assert.deepEqual([button.textContent, button.disabled], ['Reading…', true], 'its pictures can take a while');
  const file = await until(() => downloads.at(-1), 'the file');
  return { name: file.name, text: await file.blob.text() };
}
async function save() {
  const n = dash.asked('PUT /api/screen').length;
  press(savebar(), 'Save');
  await until(() => dash.asked('PUT /api/screen').length > n && savebar().hidden, 'the save');
}

const at = (x) => ({ x, y: 180, w: 100, h: 100 });
// A page of a dashboard with an ME442: an oil pump that the other does not have, a difference, and two pictures.
const theirPage = {
  layout: 'custom', assign: 'auto', settings: {},
  background: { type: 'picture', file: '4', darken: 20 },
  custom: { mode: 'free', w: 466, h: 466, items: [
    { type: 'value', key: 'rpm', ...at(60) }, { type: 'value', key: 'diff1', ...at(180) }, { type: 'value', key: '999:Oil pump', ...at(300) },
    { type: 'picture', file: '6', x: 200, y: 320, w: 60, h: 60 }, { type: 'text', text: '<img src=x>', x: 180, y: 90, w: 120, h: 40 },
  ] },
};
const theirConfig = () => ({
  ...original,
  theme: { background: '#000000', value: '#FFEE00', label: '#808080', unit: '#BDBDBD', bar: '#9C9C9C', needle: '#FF4A1C' },
  differences: [{ id: 1, a: 'oil_temp', b: 'clt' }],
  values: [{ key: 'rpm', label: 'Revs', alerts: [{ when: 'above', limit: 7000, style: 'flash', color: '#FF0000' }] },
    { key: 'diff1', label: 'Oil over water' }, { key: '999:Oil pump', label: '<b>Pump</b>', unit: 'bar', alerts: [{ when: 'below', limit: 1, style: 'screen', color: '#FF0000' }] }, { key: 'clt' }],
  pages: [theirPage], activePage: 0,
});

// Makes the file on the page itself, and puts the dashboard back as it was.
async function theirFile() {
  await call('PUT', '/api/background/4', anim(0xf800));
  await call('PUT', '/api/background/6', anim(0x07e0));
  await call('PUT', '/api/screen', theirConfig());
  await open();
  const file = await saveAsFile();
  bench.leave();
  await call('PUT', '/api/screen', original);
  for (const id of await files()) await call('DELETE', `/api/background/${id}`);
  dash.requests.length = 0;
  bench.toasts.length = 0;
  return file;
}

test('save as a file: the page with its pictures, and nothing of the dashboard itself', async () => {
  const { name, text } = await theirFile();
  assert.equal(name, 'page-1.page.json');
  const file = JSON.parse(text);
  assert.equal(file.format, 'canchecked-page');
  assert.deepEqual(Object.keys(file.pictures), ['4', '6']);
  assert.equal(file.theme.value, '#FFEE00');
  assert.deepEqual(file.differences, [{ id: 1, a: 'oil_temp', b: 'clt' }]);
  for (const no of ['ssid', 'password', 'hostname', 'startup', 'shiftLight', 'brightness']) assert.ok(!text.includes(no), no);
});

test('a page with automatic values keeps those that are on it now', async () => {
  await open();
  const { text } = await saveAsFile();
  const { assign } = JSON.parse(text).page;
  assert.ok(Array.isArray(assign) && assign.includes('rpm'), String(assign));
});

test('a picture that is not on the dashboard is left out, and it says so', async () => {
  await call('PUT', '/api/background/6', anim(0x07e0));
  await call('PUT', '/api/screen', theirConfig());
  await open();
  const { text } = await saveAsFile();
  assert.deepEqual(Object.keys(JSON.parse(text).pictures), ['6']);
  assert.match(toast()[0], /A picture that is not on the dashboard any more could not go along/);
});

test('to a dashboard with another profile: a new page, a draft until it is saved', async () => {
  const { text } = await theirFile();
  await call('PUT', '/api/background/1', anim(0x001f));
  await open();
  await choose(text);
  const box = await bench.dialog();
  assert.match(dialogText(box), /<b>Pump<\/b>: not in your profile/);
  assert.equal(box.querySelectorAll('b, img').length, 0, 'texts of the file are never HTML');
  assert.match(dialogText(box), /With your own settings, as they are in your value list already: Revs/);
  const switches = box.querySelectorAll('input').filter((i) => i.type === 'checkbox');
  assert.equal(switches.length, 2);
  assert.ok(switches.every((i) => !i.checked), 'no alert is on by itself');
  assert.match(dialogText(box), /Revs above 7000/);
  assert.match(dialogText(box), /<b>Pump<\/b> below 1 bar/);
  assert.equal(savebar().hidden, true);
  press(box, 'Open');
  await until(() => hasText(view, 'span', '3 of 8'), 'the new page');

  // The dashboard has only two pictures more. Its own is as it was.
  assert.deepEqual(await files(), ['1', '2', '3']);
  assert.equal(dash.asked('PUT /api/screen').length, 0);
  assert.equal(savebar().hidden, false);
  const cfg = draft();
  assert.deepEqual(cfg.pages.slice(0, 2), original.pages);
  assert.deepEqual(cfg.values.slice(0, original.values.length), original.values);
  assert.equal(cfg.pages[2].background.file, '2');
  assert.equal(cfg.pages[2].custom.items.find((it) => it.type === 'picture').file, '3');
  assert.equal(cfg.pages[2].theme.value, '#FFEE00');
  assert.ok(hasText(view, 'button', 'Use mine instead'));
  assert.equal(JSON.stringify(cfg.values.slice(original.values.length)).includes('alerts'), false);

  await save();
  const now = (await call('GET', '/api/screen')).config;
  assert.deepEqual(now.pages.slice(0, 2), original.pages);
  assert.deepEqual(now.pages[2].theme, cfg.pages[2].theme);
  assert.equal(now.values.at(-1).auto, false);
  // Pages that choose their values themselves show what they did.
  const slots = async (screen) => (await call('POST', '/api/preview?page=0', screen)).slots.map((s) => s.key);
  assert.deepEqual(await slots(now), await slots(original));
  // Discarding something later leaves the pictures alone.
  press(view, '+ Add page');
  press(savebar(), 'Discard');
  press(await bench.dialog(), 'Discard');
  await until(() => savebar().hidden);
  await dash.quiet();
  assert.deepEqual(await files(), ['1', '2', '3']);
});

test('another value for the one the profile does not have, and an alert that was chosen', async () => {
  const { text } = await theirFile();
  await open();
  await choose(text);
  const box = await bench.dialog();
  enter(box.querySelectorAll('select').find((s) => s.parentNode.textContent.includes('Pump')), 'clt');
  const switches = () => box.querySelectorAll('input').filter((i) => i.type === 'checkbox');
  assert.equal(switches().length, 1, 'the alert of the other value is gone');
  switches()[0].checked = true;
  switches()[0].fire('change');
  press(box, 'Open');
  await until(() => hasText(view, 'span', '3 of 8'));
  const cfg = draft();
  assert.equal(cfg.pages[2].custom.items[2].key, 'clt');
  assert.ok(!cfg.values.some((v) => v.key === '999:Oil pump'));
  const mine = original.values.find((v) => v.key === 'rpm');
  assert.deepEqual(cfg.values.find((v) => v.key === 'rpm').alerts, [...(mine.alerts || []), theirConfig().values[0].alerts[0]]);
});

test('Cancel changes nothing, and Discard takes the pictures off again', async () => {
  const { text } = await theirFile();
  await open();
  await choose(text);
  press(await bench.dialog(), 'Cancel');
  await dash.quiet();
  assert.equal(savebar().hidden, true);
  assert.deepEqual(await files(), []);
  await choose(text);
  press(await bench.dialog(), 'Open');
  await until(() => hasText(view, 'span', '3 of 8'));
  assert.deepEqual(await files(), ['1', '2']);
  press(savebar(), 'Discard');
  press(await bench.dialog(), 'Discard');
  await until(() => savebar().hidden);
  await until(() => dash.asked('DELETE /api/background/2').length === 1);
  await dash.quiet();
  assert.deepEqual(await files(), []);
  assert.deepEqual((await call('GET', '/api/screen')).config, original);
});

test('all 8 pages in use: asks which one may go, and says which rule goes with it', async () => {
  const { text } = await theirFile();
  const pages = Array.from({ length: 8 }, () => ({ layout: 'grid6', assign: 'auto', settings: {} }));
  await call('PUT', '/api/screen', { ...original, pages, activePage: 0, pageRules: [{ key: 'rpm', when: 'above', limit: 5000, page: 4 }] });
  await open();
  await choose(text);
  const box = await bench.dialog();
  assert.match(dialogText(box), /All 8 pages are in use/);
  assert.equal(byText(box, 'button', 'Open').disabled, true);
  enter(control(box, 'The page that goes'), '4');
  assert.match(dialogText(box), /Rule 1 shows that page by itself and goes too/);
  press(box, 'Open');
  await until(() => savebar() && !savebar().hidden, 'the new page');
  const cfg = draft();
  assert.equal(cfg.pages.length, 8);
  assert.equal(cfg.pages[7].layout, 'custom');
  assert.deepEqual(cfg.pageRules || [], []);
});

test('no room for the pictures: said before anything is sent, and it can be opened without them', async () => {
  const { text } = await theirFile();
  await open();
  const put = () => dash.requests.filter((r) => r.method === 'PUT');
  dash.answers['GET /api/background'] = { json: { ok: true, files: [], max: 32, maxBytes: 2097152, free: 71 * 1024 } };
  await choose(text);
  let box = await bench.dialog();
  assert.match(dialogText(box), /They do not fit: there is 71 KB free on the dashboard/);
  assert.equal(byText(box, 'button', 'Open').disabled, true);
  press(box, 'Cancel');
  await wait(5);
  dash.answers['GET /api/background'] = { json: { ok: true, files: Array.from({ length: 31 }, (_, i) => ({ id: String(i + 1), size: 10 })), max: 32, maxBytes: 2097152, free: 5e6 } };
  await choose(text);
  box = await bench.dialog();
  assert.match(dialogText(box), /All 32 places for pictures are in use/);
  const without = control(box, 'Open it without the pictures');
  without.checked = true;
  without.fire('change');
  delete dash.answers['GET /api/background'];
  press(box, 'Open');
  await until(() => hasText(view, 'span', '3 of 8'));
  assert.equal(put().length, 0);
  const page = draft().pages[2];
  assert.equal(page.background, undefined);
  assert.equal(page.custom.items.some((it) => it.type === 'picture'), false);
});

test('closed while a picture is on its way: it goes again, and nothing changes', async () => {
  const { text } = await theirFile();
  await open();
  await choose(text);
  const box = await bench.dialog();
  press(box, 'Open');
  document.fire('keydown', { key: 'Escape' });
  await until(() => !document.body.querySelector('.overlay'));
  await wait(50);
  await dash.quiet();
  assert.deepEqual(await files(), []);
  assert.equal(savebar().hidden, true);
  assert.ok(hasText(view, 'span', '2 of 8'));
});

test('a picture that came on the dashboard while the dialog was open is not replaced', async () => {
  const { text } = await theirFile();
  await open();
  await choose(text);
  const box = await bench.dialog();
  await call('PUT', '/api/background/1', anim(0x1234, 16));
  press(box, 'Open');
  await until(() => hasText(view, 'span', '3 of 8'));
  assert.deepEqual(await files(), ['1', '2', '3']);
  assert.equal(draft().pages[2].background.file, '2');
  assert.equal((await call('GET', '/api/background')).files.find((f) => f.id === '1').width, 16);
});

test('all 8 differences in use: said, and its place stays empty or gets another value', async () => {
  const { text } = await theirFile();
  await call('PUT', '/api/screen', { ...original, differences: Array.from({ length: 8 }, (_, i) => ({ id: i + 1, a: 'rpm', b: `${700 + i}:B` })) });
  const doc = JSON.parse(text);
  doc.values.find((v) => v.key === 'diff1').alerts = [{ when: 'above', limit: 30, style: 'number' }];
  await open();
  await choose(JSON.stringify(doc));
  const box = await bench.dialog();
  assert.match(dialogText(box), /Oil over water: all 8 differences are in use, so it cannot be added/);
  assert.ok(!dialogText(box).includes('Oil over water above 30'), 'no alert for what is not added');
  press(box, 'Open');
  await until(() => hasText(view, 'span', '3 of 8'));
  assert.equal(draft().differences.length, 8);
  assert.ok(!JSON.stringify(draft().pages[2]).includes('diff'));
});

test('a picture that cannot be stored halfway: what came before it goes again, and nothing changes', async () => {
  const { text } = await theirFile();
  await open();
  dash.answers['PUT /api/background/2'] = { status: 507, json: { ok: false, error: 'Not enough room on the dashboard.' } };
  await choose(text);
  const box = await bench.dialog();
  press(box, 'Open');
  await until(() => dialogText(box).includes('The page was not added: a picture could not be stored. Not enough room on the dashboard.'));
  assert.deepEqual(await files(), []);
  press(box, 'Cancel');
  await wait(5);
  delete dash.answers['PUT /api/background/2'];
  assert.equal(savebar().hidden, true);
  assert.ok(hasText(view, 'span', '2 of 8'));
});

test('a file that is damaged, newer, or something else changes nothing', async () => {
  const { text } = await theirFile();
  await open();
  const doc = JSON.parse(text);
  for (const [bad, why] of [
    [text.slice(0, 500), /not a page, or only a part of one/],
    [JSON.stringify({ ...doc, schema: 2 }), /newer version\. Update the dashboard first/],
    [JSON.stringify({ ...doc, pictures: { ...doc.pictures, 6: { ...doc.pictures[4], sha256: doc.pictures[6].sha256 } } }), /damaged: one of its pictures/],
    ['{"format":"canchecked-backup","schema":1}', /This is a backup/],
    ['<html>', /not a page/],
  ]) {
    const n = bench.toasts.length;
    await choose(bad);
    await until(() => bench.toasts.length > n, 'the message');
    assert.match(toast()[0], why);
    assert.equal(toast()[1], 'bad');
  }
  assert.equal(savebar().hidden, true);
  assert.equal(document.body.querySelector('.overlay'), null);
  assert.deepEqual(await files(), []);
});
