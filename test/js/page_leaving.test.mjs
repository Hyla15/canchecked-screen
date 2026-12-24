// What is still on its way when the user does something else: an upload while Save is tapped, a tab that is left and opened again,
// another phone that changes the profile, a file that cannot be read (docs/hardening.md, findings 86 to 97). Nothing that was
// chosen gets lost without a word, and nothing looks idle while it is busy.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { afterEach, beforeEach, test } from 'node:test';

import { byText, control, enter, hasText, press, until, wait } from './fake_browser.mjs';
import { makeGif } from './gif_maker.mjs';
import { pageBench, startDashboard } from './mock_dashboard.mjs';
import { encodeAnimation } from '../../web/js/model/boot_anim.js';
import { MAX_GIF_WORK, decodeGif } from '../../web/js/model/gif.js';
import { draftWithValues } from '../../web/js/model/screen.js';
import { normalizeMapping } from '../../web/js/profile/mapping.js';
import { replace } from '../../web/js/ui.js';
import * as display from '../../web/js/pages/display.js';
import * as network from '../../web/js/pages/network.js';
import * as profiles from '../../web/js/pages/profiles.js';
import * as update from '../../web/js/pages/update.js';
import { root } from '../../tools/cli.mjs';

let dash;
let bench;
let view;
const JSON_TYPE = { 'Content-Type': 'application/json' };
const direct = async (method, path, body) => (await dash.real(dash.base + path, {  // another phone
  method, headers: JSON_TYPE, ...(body === undefined ? {} : { body: JSON.stringify(body) }),
})).json();
const theirs = async () => (await direct('GET', '/api/screen')).config;
const putPicture = (id) => dash.real(`${dash.base}/api/background/${id}`, {
  method: 'PUT', headers: { 'Content-Type': 'application/octet-stream' },
  body: encodeAnimation({ width: 4, height: 4, frameMs: 100, frames: [new Array(16).fill(0xF800)] }),
});

beforeEach(async () => {
  dash = await startDashboard();
  bench = pageBench(dash);
  ({ view } = bench);
});
afterEach(async () => {
  for (const go of gates.splice(0)) go();  // also when the test failed: close() waits for what was asked
  await bench.close();
  dash.stop();
});

const card = (title) => view.children.find((c) => c.querySelector('h2, summary')?.textContent.startsWith(title));
const savebar = () => document.body.querySelector('.savebar');
const draft = (key = 'display') => JSON.parse(sessionStorage.getItem(`draft.${key}`))?.draft;
const unsaved = () => !!savebar() && !savebar().hidden;
function again() {  // to another tab, whose own things come in the place of these
  bench.leave();
  replace(view);
}
// An answer that waits until it may come; the request itself goes to the mock server then.
const gates = [];
function held(...keys) {
  let go;
  const gate = new Promise((r) => { go = r; });
  gates.push(go);
  for (const key of keys) dash.answers[key] = () => gate.then(() => undefined);
  return () => {
    for (const key of keys) delete dash.answers[key];
    go();
  };
}
const asked = (method, path) => until(() => dash.requests.find((r) => r.method === method && r.path.startsWith(path)), `${method} ${path}`);
async function pick(file) {
  const input = await until(() => document.body.children.find((i) => i.type === 'file'), 'the file dialog');
  input.files = [file];
  input.fire('change');
}
const inCloud = (name) => Object.assign(new File(['x'], name), {
  arrayBuffer: () => Promise.reject(new DOMException('The requested file could not be read.')), text: () => Promise.reject(new DOMException('The requested file could not be read.')),
});

// ---- a restart ---------------------------------------------------------------------------------------

// To the page the same numbers mean that nothing changed. They began at 1 at every start: a page that was open meanwhile took
// the pages, or the profile, of now for those that it had, showed values under other names, and saved over what another phone made.
test('after a restart the numbers of the settings and of the profile are never those of before', async () => {
  const seen = new Set();
  for (let i = 0; i < 20; i++) {
    await direct('POST', '/__restarted');
    const { gen, pg } = await direct('GET', '/api/catalog');
    assert.ok(!seen.has(gen) && !seen.has(pg) && gen > 0 && pg > 0, `${gen}, ${pg}`);
    seen.add(gen).add(pg);
  }
  const runtime = readFileSync(join(root, 'src/app/runtime.cpp'), 'utf8');
  assert.match(runtime, /firstNumber\(\) \{ return esp_random\(\)/, 'as the firmware does');
  assert.match(runtime, /generation\{firstNumber\(\)\};\s*uint32_t profileGeneration = firstNumber\(\);/);
});

test('what another phone saved before a restart is not saved over by a page that stayed open', async () => {
  await openDisplay();
  const mine = await direct('GET', '/api/screen');
  await direct('PUT', '/api/screen', { ...mine.config, theme: { ...mine.config.theme, needle: '#00FF00' } });
  await direct('POST', '/__restarted');
  control(view, 'Pixel shift').click();
  press(savebar(), 'Save');
  await bench.toasted('Not saved yet: choose at the top of this page whose changes to keep.');
  assert.equal((await theirs()).theme.needle, '#00FF00');
});

// ---- Display -----------------------------------------------------------------------------------------

async function openDisplay(...titles) {
  await bench.open(display);
  for (const t of titles) card(t).open = true;
  await until(() => hasText(view, 'text', 'RPM'), 'the preview');
}

const PLACES = ['1', '2', '3', '4', '5', '6'].map((id) => `PUT /api/background/${id}`);
// Begins the upload of a page background; resolves to what lets it end.
async function uploadBackground() {
  const look = card('Background and colours');
  press(look, 'Picture');
  const input = await until(() => look.querySelectorAll('input').find((i) => i.type === 'file'));
  input.files = [Object.assign(new File([new Uint8Array(100)], 'car.jpg'), { picture: { width: 600, height: 600 } })];
  input.fire('change');
  const send = await until(() => look.querySelectorAll('button').find((b) => b.textContent === 'Upload to the dashboard' && !b.disabled), 'the converted picture');
  const end = held(...PLACES);
  send.click();
  await asked('PUT', '/api/background/');
  return end;
}

test('Save while a picture is uploaded: the picture is not saved yet, and it stays chosen', async () => {
  await openDisplay('Background and colours');
  control(view, 'Pixel shift').click();
  const pictureThere = await uploadBackground();
  const saved = held('PUT /api/screen');
  press(savebar(), 'Save');
  await asked('PUT', '/api/screen');
  pictureThere();
  await bench.toasted('Uploaded. Save to show it on the screen.');
  saved();
  await bench.toasted('Saved. Note: What was uploaded meanwhile is not on the screen yet: save once more.');
  await until(unsaved, 'the save bar');
  assert.equal((await theirs()).pages[0].background, undefined);
  assert.equal(draft().pages[0].background.type, 'picture');
  bench.toasts.length = 0;
  press(savebar(), 'Save');
  await bench.toasted('Saved. The screen shows it now.');
  assert.equal((await theirs()).pages[0].background.type, 'picture');
  assert.equal(unsaved(), false);
});

test('a picture goes to the page it was uploaded for, also when that page is moved or deleted meanwhile', async () => {
  await openDisplay('Background and colours');
  let end = await uploadBackground();
  const pages = () => card('Pages');
  press(pages(), '↓');  // page 1 becomes page 2
  end();
  await bench.toasted('Uploaded.');
  assert.deepEqual(draft().pages.map((p) => p.background?.type), [undefined, 'picture']);

  bench.toasts.length = 0;
  const uploadedFor = byText(card('Background and colours'), 'button', /^Page 2|^2$/)?.getAttribute('aria-pressed') === 'true' ? 1 : 0;
  end = await uploadBackground();
  press(pages(), new RegExp(`^Page ${uploadedFor + 1}`));
  press(view, 'Delete');
  press(await bench.dialog(), 'Delete');
  await until(() => draft().pages.length === 1, 'the page to go');
  const before = JSON.stringify(draft().pages);
  end();
  await bench.toasted('The upload is done, but its page is gone.');
  assert.equal(JSON.stringify(draft().pages), before);
});

test('no Save in between while a picture is removed', async () => {
  await putPicture('3');
  const screen = await theirs();
  screen.pages[0].background = { type: 'picture', file: '3' };
  await direct('PUT', '/api/screen', screen);
  await openDisplay('Background and colours');
  control(view, 'Pixel shift').click();
  const look = card('Background and colours');
  const tile = () => [...look.querySelectorAll('.bg-file')].find((f) => f.textContent.startsWith('Picture 3'));
  await until(tile, 'the picture');
  const gone = held('DELETE /api/background/3');
  press(tile(), 'Remove');
  press(await bench.dialog(), 'Remove');
  await asked('DELETE', '/api/background/3');
  assert.equal(view.inert, true);
  assert.equal(savebar().querySelectorAll('button').every((b) => b.disabled), true);
  gone();
  await until(() => !tile(), 'the picture to go');
  await until(() => !view.inert);
  assert.equal((await theirs()).pages[0].background, undefined);
  assert.ok(unsaved(), 'the other change is still there');
});

test('whose changes to keep is asked again after a look at another tab', async () => {
  await openDisplay();
  control(view, 'Pixel shift').click();
  await direct('PUT', '/api/screen', { ...(await theirs()), refresh: 9 });
  bench.live.say({ gen: 999 });
  await until(() => hasText(view, 'button', 'Keep mine'), 'the question');
  control(view, 'Pixel shift').click();
  control(view, 'Pixel shift').click();
  again();
  await openDisplay();
  assert.ok(hasText(view, 'button', 'Keep mine'));
});

test('a wrong number in a card that is closed: Save opens the card', async () => {
  await openDisplay('Values and alerts (');
  const values = card('Values and alerts (');
  byText(values, 'button', /^CLT/).click();
  press(values, '+ Add alert');
  enter(control(values, 'Limit'), '');
  values.open = false;
  press(savebar(), 'Save');
  await bench.toasted('Not saved: "Limit"');
  assert.equal(values.open, true);
});

test('the values that a new profile adds do not look like the change of somebody else', () => {
  const base = { values: [{ key: 'rpm' }], refresh: 5 };
  const stored = { base, draft: { ...base, refresh: 7 }, selected: 1 };
  const next = draftWithValues(stored, { values: [{ key: 'rpm' }, { key: 'clt', label: 'CLT' }, { key: 'tps' }] }, ['clt']);
  assert.deepEqual(next.base.values, [{ key: 'rpm' }, { key: 'clt', label: 'CLT' }]);
  assert.deepEqual(next.draft, { values: [{ key: 'rpm' }, { key: 'clt', label: 'CLT' }], refresh: 7 });
  assert.equal(next.selected, 1);
  assert.equal(stored.base.values.length, 1, 'the old one is not touched');
  assert.equal(draftWithValues(null, base, ['clt']), null);
});

// ---- Profiles ----------------------------------------------------------------------------------------

const DOUBTS = `VERSION "1"
BU_: ECU
BO_ 768 ME1_1: 8 ECU
 SG_ RPM : 0|16@1+ (1,0) [0|0] "rpm" ECU
BO_ 100 Extra: 8 ECU
 SG_ CLT : 0|16@1- (0.1,0) [0|0] "" ECU
 SG_ Oil_P : 16|16@1+ (0.1,0) [0|0] "kPa" ECU
BO_ 101 Extra_2: 8 ECU
 SG_ Oil_P : 16|16@1+ (1,0) [0|0] "psi" ECU
`;
const frames = () => {
  dash.answers['GET /api/frames'] = { json: { frames: [
    { id: 768, ext: false, n: 9, dlc: 8, data: 'b80b000000000000', age: 5 }, { id: 100, ext: false, n: 9, dlc: 8, data: '4007a00f00000000', age: 5 },
    { id: 101, ext: false, n: 9, dlc: 8, data: '00003a0000000000', age: 5 },
  ] } };
};
const result = () => view.querySelector('.result');
async function makeProfile() {
  press(card('Add a profile'), 'Upload a DBC file');
  await pick(new File([DOUBTS], 'doubts.dbc'));
  press(await bench.dialog(), 'Make the profile');
}
const idle = () => until(() => !view.querySelector('.banner-info'), 'the page to finish');

test('changes in Advanced that were kept are in sight again, and never go without a question', async () => {
  frames();
  await bench.open(profiles);
  await makeProfile();
  await until(result, 'the result');
  await idle();
  press(result(), /°F/);
  await until(unsaved, 'the save bar');
  const mine = JSON.stringify(draft('profile-advanced'));
  again();
  await bench.open(profiles);
  assert.equal(profiles.isDirty(), true);
  await until(unsaved, 'the save bar');
  assert.equal(card('Advanced').open, true);
  assert.equal(JSON.stringify(draft('profile-advanced')), mine);

  const item = card('Profiles').querySelectorAll('.item').find((i) => !i.textContent.includes('active'));
  item.querySelector('button').click();
  press(card('Profiles'), 'Use this profile');
  const q = await bench.dialog();
  assert.match(q.textContent, /Discard your changes in Advanced\?/);
  press(q, 'Cancel');
  assert.equal(JSON.stringify(draft('profile-advanced')), mine);
});

test('the changes of a profile stay when another phone chose another one, and come back with it', async () => {
  await bench.open(profiles);
  const [first, second] = (await direct('GET', '/api/profiles')).profiles;
  const mapping = normalizeMapping(await direct('GET', `/api/profiles/file?id=${second.id}&name=mapping.json`));
  sessionStorage.setItem('draft.profile-advanced', JSON.stringify({ id: second.id, base: 'x', draft: { mapping: { ...mapping, channels: {} }, can: { bitrate: 500000, bitrateMode: 'auto' } } }));
  bench.live.say({ pg: 1 });
  const item = card('Profiles').querySelectorAll('.item').find((i) => i.textContent.startsWith(second.name));
  item.querySelector('button').click();
  press(card('Profiles'), 'Use this profile');
  await bench.toasted(`The dashboard uses "${second.name}" now.`);
  assert.ok(sessionStorage.getItem('draft.profile-advanced'));
  await until(() => card('Advanced').open, 'the changes');
  assert.notEqual(first.id, second.id);
});

test('another phone chooses another profile: the list says so, and so does Save', async () => {
  await bench.open(profiles);
  const [first, second] = (await direct('GET', '/api/profiles')).profiles;
  bench.live.say({ pg: 1 });
  const active = () => card('Profiles').querySelectorAll('.item').find((i) => i.querySelector('.badge.on'))?.querySelector('.title').textContent;
  assert.ok(active().startsWith(first.name));
  await direct('POST', '/api/profiles/active', { id: second.id });
  bench.live.say({ pg: 2 });
  await until(() => active().startsWith(second.name), 'the other profile');
  assert.equal(card('Advanced').querySelector('summary').textContent, `Advanced: ${second.name}`);

  // With something unsaved, which is out of sight then.
  card('Advanced').open = true;
  await until(() => hasText(card('Advanced'), 'button', /^250/), 'Advanced');
  press(card('Advanced'), /^250/);
  await until(unsaved, 'the save bar');
  await direct('POST', '/api/profiles/active', { id: first.id });
  bench.live.say({ pg: 3 });
  await bench.toasted(`The dashboard uses another profile now. Your changes to "${second.name}" are not saved`);
  assert.equal(unsaved(), false);
  await direct('POST', '/api/profiles/active', { id: second.id });
  bench.live.say({ pg: 4 });
  await until(unsaved, 'the changes again');
});

test('an upload that ends after the tab was left says so, and its questions are there', async () => {
  frames();
  await bench.open(profiles);
  const end = held('POST /api/profiles/commit');
  await makeProfile();
  await asked('POST', '/api/profiles/commit');
  again();
  end();
  await bench.toasted('"doubts" is active. More about it is on the Profiles tab.');
  await bench.open(profiles);
  await until(() => result()?.querySelector('.doubts'), 'the questions');
  press(result(), 'Advanced');
  assert.equal(card('Advanced').open, true);
  await dash.quiet();

  // And when the tab is open again before it ends.
  press(result(), 'Close');
  const later = held('POST /api/profiles/commit');
  dash.requests.length = 0;
  await makeProfile();
  await asked('POST', '/api/profiles/commit');
  again();
  await bench.open(profiles);
  assert.equal(result(), null);
  later();
  await until(() => result()?.querySelector('.doubts'), 'the questions');
});

test('the first of two quick visits does not switch off the questions of the second', async () => {
  const leaveFirst = await profiles.mount(document.createElement('div'), {
    live: bench.live, toast: () => {}, navigate: () => {}, catalog: { get: async () => ({ pg: 1, values: [] }) },
  });
  await bench.open(profiles);
  leaveFirst();
  const { profiles: list } = await direct('GET', '/api/profiles');
  sessionStorage.setItem('draft.profile-advanced', JSON.stringify({ id: list.find((p) => p.active).id, base: 'x', draft: {} }));
  assert.equal(profiles.isDirty(), true);
});

test('a file that the phone cannot read says what to do, everywhere', async () => {
  await bench.open(profiles);
  for (const button of ['Upload a DBC file', 'Import a profile file']) {
    bench.toasts.length = 0;
    press(card('Add a profile'), button);
    await pick(inCloud('x.dbc'));
    await bench.toasted('This file could not be read. Is it in the cloud?');
  }
  again();
  await bench.open(update);
  await until(() => hasText(view, 'button', 'Choose file'), 'the card');
  const input = card('Install a file').querySelector('input');
  input.files = [inCloud('firmware.bin')];
  input.fire('change');
  await until(() => hasText(card('Install a file'), 'div', /^This file could not be read\./), 'the reason');
});

// ---- Update and Network --------------------------------------------------------------------------------

test('a backup that is being put back is in sight after a look at another tab', async () => {
  const files = [];
  document.addEventListener('click', (e) => { if (e.target.download) files.push(e.target); }, true);
  const blobs = [];
  const { createObjectURL } = URL;
  URL.createObjectURL = (b) => { blobs.push(b); return createObjectURL.call(URL, b); };
  try {
    await bench.open(update);
    press(card('Backup'), 'Save a backup');
    await until(() => blobs.length, 'the backup');
    await until(() => !byText(card('Backup'), 'button', 'Save a backup').disabled);
  } finally {
    URL.createObjectURL = createObjectURL;
  }
  press(card('Backup'), 'Put a backup back');
  await pick(new File([await blobs[0].text()], 'x.backup.json'));
  const end = held('POST /api/profiles/active');
  press(await bench.dialog(), 'Put it back');
  await asked('POST', '/api/profiles/active');
  again();
  await bench.open(update);
  assert.equal(update.isDirty(), true, 'a reload would stop it');
  assert.ok(hasText(card('Backup'), 'div', /^Switching to the profile/));
  assert.equal(byText(card('Backup'), 'button', 'Put a backup back').disabled, true);
  assert.equal(card('Install a file').inert, true);
  end();
  await until(() => hasText(card('Backup'), 'strong', 'The backup is back'), 'the result');
  assert.equal(update.isDirty(), false);
  assert.equal(card('Install a file').inert, false);
  again();
  await bench.open(update);
  assert.ok(!hasText(card('Backup'), 'strong', 'The backup is back'), 'it was seen');
});

test('no backup is put back while firmware comes in: the dashboard restarts after it', async () => {
  const state = await (await dash.real(`${dash.base}/api/update`)).json();
  dash.answers['GET /api/update'] = { json: { ...state, uploading: true } };
  await bench.open(update);
  await until(() => card('Backup').inert === true, 'the card to be closed');
});

test('Network: no form before there is an answer', async () => {
  const end = held('GET /api/wifi');
  const opening = bench.open(network);
  await wait(5);
  const button = byText(view, 'button', 'Add a network');
  assert.equal(button.hidden, true);
  end();
  await opening;
});

// ---- files made to do harm --------------------------------------------------------------------------------

test('a small GIF of very many large frames is refused at once', () => {
  const few = makeGif({ width: 8, height: 8, palette: [[0, 0, 0], [255, 0, 0]], frames: [{ indices: new Array(64).fill(1), delay: 5 }] });
  const at = few.indexOf(0x2c);
  const frame = few.slice(at, few.length - 1);
  frame.set([4096 & 255, 4096 >> 8, 4096 & 255, 4096 >> 8], 5);  // it says that it is 4096 x 4096
  const bytes = [...few.slice(0, at)];
  bytes[6] = bytes[8] = 0;
  bytes[7] = bytes[9] = 16;
  for (let i = 0; i < 100; i++) bytes.push(0x21, 0xf9, 4, 0, 5, 0, 0, 0, ...frame);
  bytes.push(0x3b);
  assert.ok(MAX_GIF_WORK <= 1e9);  // some 5 s here
  assert.throws(() => decodeGif(new Uint8Array(bytes), { maxWork: 1e8 }), /too many frames for its size/);
});
