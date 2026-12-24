// What goes wrong when the page is not alone: another phone saves, the page on the screen is switched, an answer does not come, or
// the tab was left while something was still on its way (docs/hardening.md, findings 65 to 75). Nothing typed or saved may get
// lost without a word.

import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';
import { join } from 'node:path';
import { after, afterEach, before, beforeEach, test } from 'node:test';

import { byText, control, enter, hasText, press, until, wait } from './fake_browser.mjs';
import { pageBench, startDashboard } from './mock_dashboard.mjs';
import { encodeAnimation } from '../../web/js/model/boot_anim.js';
import { replace } from '../../web/js/ui.js';
import * as display from '../../web/js/pages/display.js';
import * as live from '../../web/js/pages/live.js';
import * as logs from '../../web/js/pages/logs.js';
import * as network from '../../web/js/pages/network.js';
import { root } from '../../tools/cli.mjs';

let dash;
let bench;
let view;
let original;
const JSON_TYPE = { 'Content-Type': 'application/json' };
const direct = (path, init) => dash.real(`${dash.base}${path}`, init);  // another phone
const putScreen = (config) => direct('/api/screen', { method: 'PUT', body: JSON.stringify(config), headers: JSON_TYPE });
const theirs = async () => (await (await direct('/api/screen')).json()).config;
const picture = (color) => encodeAnimation({ width: 4, height: 4, frameMs: 100, frames: [new Array(16).fill(color)] });
const putPicture = (id, color) => direct(`/api/background/${id}`, { method: 'PUT', body: picture(color), headers: { 'Content-Type': 'application/octet-stream' } });

before(async () => {
  dash = await startDashboard();
  original = await theirs();
});
after(() => dash.stop());
beforeEach(async () => {
  await putScreen(original);
  bench = pageBench(dash);
  ({ view } = bench);
});
afterEach(() => bench.close());

const card = (title) => view.children.find((c) => c.querySelector('h2, summary')?.textContent.startsWith(title));
const savebar = () => document.body.querySelector('.savebar');
const draft = () => JSON.parse(sessionStorage.getItem('draft.display'))?.draft;
async function openDisplay(...titles) {
  await bench.open(display);
  for (const t of titles) card(t).open = true;
  await until(() => hasText(view, 'text', 'RPM'), 'the preview');
}
const unread = async () => {
  const info = await (await direct('/api/info')).json();
  dash.answers['GET /api/info'] = { json: { ...info, device: { ...info.device, screenUnread: true } } };
};

test('Logs: no switch writes over settings that the dashboard cannot read', async () => {
  await unread();
  await bench.open(logs);
  const settings = await until(() => view.querySelectorAll('details.card').find((d) => hasText(d, 'h2', 'What is logged')));
  const touch = () => control(settings, 'Marks and recording on the screen');
  const was = touch().checked;
  touch().click();
  await bench.toasted('Not saved: the dashboard cannot read your pages and alerts now');
  assert.equal(dash.asked('PUT /api/screen').length, 0);
  assert.equal(touch().checked, was, 'and it does not look saved');
});

test('Logs: a setting that is not saved goes back', async () => {
  await bench.open(logs);
  const settings = await until(() => view.querySelectorAll('details.card').find((d) => hasText(d, 'h2', 'What is logged')));
  const touch = () => control(settings, 'Marks and recording on the screen');
  const was = touch().checked;
  dash.answers['PUT /api/screen'] = { status: 500, json: { error: 'Busy.' } };
  touch().click();
  await bench.toasted('Not saved: Busy.');
  assert.equal(touch().checked, was);
  delete dash.answers['PUT /api/screen'];
  touch().click();
  await bench.toasted('Saved.');
  assert.equal(touch().checked, !was);
});

test('a window that is open keeps what it was opened for, and the page follows once it is closed', async () => {
  await openDisplay('Background and colours');
  await putPicture('1', 0xF800);
  const look = card('Background and colours');
  press(look, 'Picture');
  const tile = await until(() => look.querySelectorAll('.bg-file')[0], 'the picture');
  press(tile, 'Remove');
  const dialog = await bench.dialog();
  await putScreen({ ...original, activePage: 1 });
  bench.live.say({ gen: 999 });
  await until(() => dash.asked('GET /api/screen').length > 1, 'the look at what changed');
  await wait(20);
  assert.ok(!hasText(card('Pages'), 'button', /^Page 2On screen/), 'not under the window');
  press(dialog, 'Cancel');
  await until(() => !document.body.querySelector('.overlay'));
  bench.live.say({ gen: 999 });
  await until(() => hasText(card('Pages'), 'button', /^Page 2On screen/), 'the page on the screen');
});

test('it asks for the settings once while somebody types, not at every live message', async () => {
  await openDisplay('Values and alerts (');
  const list = card('Values and alerts (');
  byText(list, 'button', /^CLT/).click();
  const field = control(list, 'Label');
  field.focus();
  await putScreen({ ...original, activePage: 1 });
  dash.requests.length = 0;
  for (let i = 0; i < 20; i++) {
    bench.live.say({ gen: 999 });
    await wait(3);
  }
  assert.equal(dash.asked('GET /api/screen').length, 1);
  field.blur();
  await until(() => hasText(card('Pages'), 'button', /^Page 2On screen/), 'the page, once nobody types');
});

test('a save of which the answer did not come is not the change of somebody else', async () => {
  await openDisplay();
  control(view, 'Pixel shift').click();
  dash.answers['PUT /api/screen'] = async (r) => {
    await direct('/api/screen', { method: 'PUT', body: JSON.stringify(r.body), headers: JSON_TYPE });
    return { status: 503, json: { error: 'The dashboard is not reachable.' } };
  };
  press(savebar(), 'Save');
  await bench.toasted('Not saved');
  delete dash.answers['PUT /api/screen'];
  bench.live.say({ gen: 999 });
  await bench.toasted('Your last changes were saved after all.');
  assert.ok(!hasText(view, 'button', 'Use theirs'));
  assert.equal(savebar().hidden, true);
  assert.equal(draft(), undefined);
});

test('removing a picture keeps what another phone saved, also when there is something unsaved here', async () => {
  for (const edited of [false, true]) {
    const shown = { ...original, pages: original.pages.map((p, i) => (i ? p : { ...p, background: { type: 'picture', file: '3' } })) };
    await putPicture('3', 0x07E0);
    await putScreen(shown);
    await openDisplay('Background and colours');
    if (edited) control(view, 'Pixel shift').click();
    const look = card('Background and colours');
    const tile = () => [...look.querySelectorAll('.bg-file')].find((f) => f.textContent.startsWith('Picture 3'));
    await until(tile, 'the picture');
    await putScreen({ ...shown, refresh: 9 });  // no live message tells about it
    press(tile(), 'Remove');
    press(await bench.dialog(), 'Remove');
    await until(() => !tile(), 'the picture to go');
    const now = await theirs();
    assert.equal(now.refresh, 9, 'what the other phone saved');
    assert.equal(now.pages[0].background, undefined);
    assert.equal(hasText(view, 'button', 'Keep mine'), edited, 'and with changes here it still asks');
    bench.leave();
    sessionStorage.removeItem('draft.display');
  }
});

test('an upload that ends after the tab was left does not bring an old draft back', async () => {
  await openDisplay('Background and colours');
  const look = card('Background and colours');
  press(look, 'Picture');
  const input = await until(() => look.querySelectorAll('input').find((i) => i.type === 'file'));
  input.files = [Object.assign(new File([new Uint8Array(100)], 'car.jpg'), { picture: { width: 600, height: 600 } })];
  input.fire('change');
  const send = await until(() => look.querySelectorAll('button').find((b) => b.textContent === 'Upload to the dashboard' && !b.disabled), 'the converted picture');
  let end;
  const gate = new Promise((r) => { end = r; });
  for (const id of ['1', '2', '3', '4', '5', '6']) dash.answers[`PUT /api/background/${id}`] = () => gate.then(() => undefined);
  send.click();
  await until(() => dash.requests.some((r) => /^\/api\/background\/\d/.test(r.path) && r.method === 'PUT'), 'the upload');
  let before;
  try {
    bench.leave();
    replace(view);
    await openDisplay();
    control(view, 'Pixel shift').click();
    before = JSON.stringify(draft());
  } finally {
    end();
  }
  await bench.toasted('The upload is done.');
  await wait(20);
  assert.equal(JSON.stringify(draft()), before);
});

test('a picture never goes to a place that another phone took meanwhile', () => {
  // The list is asked for again right before the place is chosen.
  const read = (f) => readFileSync(join(root, 'web/js/pages', f), 'utf8');
  assert.match(read('display_look.js'), /await loadBgFiles\(true\);[^\n]*\n(?:(?!uploadTarget)[\s\S])*uploadTarget\(bgPick/);
  assert.match(read('item_art.js'), /await pictures\.list\(true\);[^\n]*\n\s*const id = pictures\.freePlace\(\)/);
});

const wifi = (more = {}) => ({ json: {
  settings: { ap: { ssid: 'MX5-Dash', mode: 'always', minutes: 10 }, hostname: 'mx5dash', page: { open: false, hasPassword: false },
    sta: { enabled: true, networks: [{ ssid: 'Home', hasPassword: true }] } },
  status: { hostname: 'mx5dash', ap: { on: true, ssid: 'MX5-Dash', ip: '192.168.4.1', clients: 1 }, sta: { enabled: true, state: 'connected', ssid: 'Home', ip: '10.0.0.5', rssi: -60 } },
  ownWifi: true, ...more,
} });

test('Network: saving one card keeps what was typed in the other', async () => {
  dash.answers['GET /api/wifi'] = wifi();
  dash.answers['PUT /api/wifi'] = { json: { ok: true } };
  await bench.open(network);
  const page = card('This page on your networks');
  const ap = view.children.find((c) => c.querySelector('summary')?.textContent === 'Dashboard Wi-Fi');
  control(page, 'Open the page from these networks too').click();
  enter(control(page, 'Password for the page'), 'garage door');
  enter(control(ap, 'Name on the network'), 'miata');
  press(ap, 'Save');
  await bench.toasted('Saved.');
  assert.equal(control(page, 'Open the page from these networks too').checked, true);
  assert.equal(control(page, 'Password for the page').value, 'garage door');

  enter(control(ap, 'Name on the network'), 'miata');
  control(card('Home network or hotspot'), 'Use a home network or hotspot').click();
  await bench.toasted('The home network is no longer used.');
  assert.equal(control(ap, 'Name on the network').value, 'miata');
  assert.equal(network.isDirty(), true);
  press(ap, 'Reset');
  assert.equal(control(ap, 'Name on the network').value, 'mx5dash');
  assert.equal(control(page, 'Password for the page').value, 'garage door', 'and Reset is of its own card');
});

test('Network: the list is only made again when it looks different', async () => {
  dash.answers['GET /api/wifi'] = wifi();
  await bench.open(network);
  const home = card('Home network or hotspot');
  const button = byText(home, 'button', 'Remove');
  const asked = dash.asked('GET /api/wifi').length;
  await until(() => dash.asked('GET /api/wifi').length > asked + 1, 'the page to look again');
  assert.equal(byText(home, 'button', 'Remove'), button, 'a tap that has this moment in it still works');
});

test('Live: the last numbers do not look like those of now without a connection', async () => {
  await bench.open(live);
  const values = view.querySelector('.values');
  assert.ok(!values.classList.contains('old'));
  bench.live.state('reconnecting');
  assert.ok(values.classList.contains('old'));
  bench.live.state('open');
  assert.ok(!values.classList.contains('old'));
});

test('a number that can be below zero can be typed on an iPhone', () => {
  // Its keypads for inputmode "decimal" and "numeric" have no minus.
  const dir = join(root, 'web/js/pages');
  let found = 0;
  for (const file of readdirSync(dir).filter((f) => f.endsWith('.js'))) {
    for (const line of readFileSync(join(dir, file), 'utf8').split('\n')) {
      if (!line.includes('inputMode')) continue;
      found++;
      assert.match(line, /min: (0|1|RPM_MIN),|'(Message length \(bytes\)|Start bit|Length \(bits\))'/, `${file}: ${line.trim()}`);
    }
  }
  assert.ok(found >= 5);
});

test('nothing is saved while it is not known what another phone saved', async () => {
  await putPicture('3', 0x07E0);
  await openDisplay('Background and colours');
  control(view, 'Pixel shift').click();
  dash.answers['GET /api/screen'] = { status: 503, json: { error: 'Busy now.' } };
  press(savebar(), 'Save');
  await bench.toasted('Not saved: Busy now.');
  assert.equal(dash.asked('PUT /api/screen').length, 0);
  assert.equal(savebar().hidden, false);

  const look = card('Background and colours');
  press(look, 'Picture');
  const tile = await until(() => [...look.querySelectorAll('.bg-file')].find((f) => f.textContent.startsWith('Picture 3')), 'the picture');
  press(tile, 'Remove');
  press(await bench.dialog(), 'Remove');
  await bench.toasted('Busy now.');
  await dash.quiet();
  assert.equal(dash.requests.filter((r) => r.method === 'DELETE').length, 0);
  delete dash.answers['GET /api/screen'];
  press(savebar(), 'Save');
  await bench.toasted('Saved.');
});

test('a save that ends after the tab was left keeps what was changed since', async () => {
  await openDisplay();
  control(view, 'Pixel shift').click();
  const go = bench.hold('PUT /api/screen');
  press(savebar(), 'Save');
  await until(() => dash.asked('PUT /api/screen').length, 'the save');
  bench.leave();
  replace(view);
  await openDisplay();
  press(view, '+ Add page');
  const mine = JSON.stringify(draft());
  go();
  await bench.toasted('Saved.');
  await dash.quiet();
  assert.equal(JSON.stringify(draft()), mine);
});

test('the tab leaves nothing behind on the page', async () => {
  for (let i = 0; i < 2; i++) {
    await openDisplay();
    bench.leave();
    replace(view);
  }
  assert.deepEqual(['pointerdown', 'keydown', 'focusout'].map((type) => view.listenerCount(type)), [0, 0, 0]);
});

test('the signals to choose from are those of the profile that another phone chose', async () => {
  await openDisplay('Values and alerts (');
  const add = () => control(view, 'Value to add');
  enter(add(), '__signals');
  await until(() => !hasText(add(), 'option', 'Show all signals of the profile…'), 'the signals');
  add().blur();
  const cat = await (await direct('/api/catalog')).json();
  await putScreen({ ...original, activePage: 1 });
  bench.live.say({ gen: 999, pg: cat.pg + 1 });
  await until(() => hasText(add(), 'option', 'Show all signals of the profile…'), 'the list to begin again');
});
