// The Profiles tab with its Advanced part (web/js/pages/profiles.js, profile_advanced.js)
// against the mock server: a DBC from the phone becomes a profile, and corrections are kept.

import assert from 'node:assert/strict';
import { resolveObjectURL } from 'node:buffer';
import { readFileSync } from 'node:fs';
import { afterEach, beforeEach, test } from 'node:test';

import { byText, control, enter, hasText, press, until, wait } from './fake_browser.mjs';
import { pageBench, startDashboard } from './mock_dashboard.mjs';
import * as profiles from '../../web/js/pages/profiles.js';

const dbc = (name) => readFileSync(new URL(`../fixtures/${name}`, import.meta.url));
const EMU = 'ECUMaster_EMU_Black_CAN_stream.dbc';

let dash;
let bench;
let view;
const JSON_TYPE = { 'Content-Type': 'application/json' };
const call = async (method, path, body) => (await fetch(path, {
  method, headers: JSON_TYPE, ...(body === undefined ? {} : { body: JSON.stringify(body) }),
})).json();

beforeEach(async () => {
  dash = await startDashboard();
  bench = pageBench(dash);
  ({ view } = bench);
});
afterEach(async () => {
  await bench.close();
  dash.stop();
});

const card = (title) => view.children.find((c) => c.querySelector('h2, summary')?.textContent.startsWith(title));
const list = () => card('Profiles');
const adv = () => card('Advanced');
const result = () => view.querySelector('.result');
const savebar = () => document.body.querySelector('.savebar');
const idle = () => until(() => !view.querySelector('.banner-info'), 'the page to finish');
const committed = () => dash.asked('POST /api/profiles/commit').at(-1)?.body;
// The last `name` sent to the dashboard.
const sent = (name) => {
  const r = dash.requests.filter((x) => x.method === 'PUT' && x.path.endsWith(`name=${name}`)).at(-1);
  return r && JSON.parse(new TextDecoder().decode(r.body));
};

// The car's messages were seen by the dashboard (not yet in its first moments).
const busAlive = () => until(async () => (await call('GET', '/api/frames')).frames.some((f) => f.n > 0), 'the CAN bus');

// Opens the actions of a profile, if they are not.
function actions(name) {
  const item = () => list().querySelectorAll('.item').find((i) => i.querySelector('.title').textContent.startsWith(name));
  if (!item().querySelector('.edit')) item().querySelector('button').click();
  return item().querySelector('.edit');
}

// Answers the file dialog that the page opened with `file` (null: cancelled).
async function pick(file) {
  const input = await until(() => document.body.querySelectorAll('input').find((i) => i.type === 'file'), 'the file dialog');
  if (file) {
    input.files = [file];
    input.fire('change');
  } else {
    input.fire('cancel');
  }
  assert.equal(input.isConnected, false);
}

// ---- the list --------------------------------------------------------------------------------------

test('lists the profiles, and what each one is', async () => {
  await bench.open(profiles);
  const items = list().querySelectorAll('.item');
  assert.equal(items.length, 3);
  assert.ok(items[0].textContent.includes('active'));
  assert.match(items[0].querySelector('.sub').textContent, /\.dbc · .*KB · changed \d{4}-\d\d-\d\d · CAN speed: auto$/);
  assert.ok(hasText(list(), 'p', /^Storage: \d+ KB of 9\.88 MB used\.$/));
  const mine = actions('ME442');
  assert.ok(!hasText(mine, 'button', 'Delete'), 'not the active one');
  list().querySelector('[aria-expanded="true"]').click();
  assert.equal(list().querySelector('.edit'), null);
});

test('a damaged profile and one without a DBC', async () => {
  const p = { id: 'a', active: true, hasDbc: false, size: 0, updatedAt: '', bitrate: 250000, autoBitrate: false };
  dash.answers['GET /api/profiles'] = {
    json: { profiles: [{ ...p, name: 'Own' }, { ...p, id: 'b', name: 'Broken', active: false, problem: 'Its profile.json is missing.' }], fsUsed: 1, fsTotal: 2 },
  };
  await bench.open(profiles);
  const subs = list().querySelectorAll('.sub').map((s) => s.textContent);
  assert.deepEqual(subs, ['No DBC: own signals only · CAN 250 kbit/s', 'Its profile.json is missing. · CAN 250 kbit/s']);
  assert.ok(hasText(list(), 'span', 'damaged'));
});

test('switch to another profile, rename it and delete the old one', async () => {
  await bench.open(profiles);
  const [first, second] = (await call('GET', '/api/profiles')).profiles;
  press(actions(second.name), 'Use this profile');
  assert.ok(hasText(view, 'div', `Switching to "${second.name}"…`));
  assert.equal(byText(list(), 'button', 'Rename').disabled, true, 'one thing at a time');
  await bench.toasted(`The dashboard uses "${second.name}" now.`);
  await idle();
  assert.equal(adv().querySelector('summary').textContent, `Advanced: ${second.name}`);

  press(actions(second.name), 'Rename');
  let q = await bench.dialog();
  enter(q.querySelector('input'), first.name);
  press(q, 'Rename');
  assert.ok(hasText(q, 'p', 'Another profile has this name.'));
  enter(q.querySelector('input'), 'My car');
  press(q, 'Rename');
  await until(() => hasText(list(), 'div', /^My car/));
  assert.equal(sent('profile.json').name, 'My car');
  await idle();
  press(actions('My car'), 'Rename');
  press(await bench.dialog(), 'Cancel');

  press(actions(first.name), 'Delete');
  q = await bench.dialog();
  assert.ok(q.textContent.includes('The built-in version can be added again'));
  press(q, 'Cancel');
  await wait(5);
  press(actions(first.name), 'Delete');
  press(await bench.dialog(), 'Delete');
  await bench.toasted(`"${first.name}" is deleted.`);
  await idle();

  press(card('Add a profile'), `Add ${first.name}`);
  await until(() => result());
  assert.equal(result().querySelector('h2').textContent, `"${first.name}" is in the list`);
  await idle();
  press(result(), 'Use this profile');
  await bench.toasted(`The dashboard uses "${first.name}" now.`);
  await until(() => !result());
});

test('what goes wrong is said', async () => {
  await bench.open(profiles);
  const second = (await call('GET', '/api/profiles')).profiles[1];
  dash.answers['POST /api/profiles/active'] = { status: 400, json: { error: 'The profile cannot be used.' } };
  press(actions(second.name), 'Use this profile');
  await bench.toasted('The profile cannot be used.');
  await idle();
  dash.answers['POST /api/profiles/active'] = {
    json: { ok: true, loaded: { fromSeed: true, problem: 'mapping.json is damaged.' }, warnings: ['rpm: not found'] },
  };
  press(actions(second.name), 'Use this profile');
  await bench.toasted(`The dashboard uses "${second.name}" now. The dashboard could not load the profile and uses its built-in copy, without changes of your own. mapping.json is damaged. rpm: not found`);
  await idle();
  dash.answers['POST /api/profiles/active'] = { json: { ok: true, loaded: { id: '', fromSeed: false, problem: "Files of profile 'x' are missing." } } };
  press(actions(second.name), 'Use this profile');
  await until(() => bench.toasts.some(([t]) => /so there are no values and NO ALERTS\. Files of profile 'x' are missing\./.test(t)), 'the message');
});

test('export a profile and import it again', async () => {
  await bench.open(profiles);
  const first = (await call('GET', '/api/profiles')).profiles[0];
  let file = null;
  document.addEventListener('click', (e) => { if (e.target.download) file = e.target; });
  press(actions(first.name), 'Export');
  await bench.toasted('Saved as a file.');
  assert.equal(file.download, `${first.id}.profile.json`);
  const text = await resolveObjectURL(file.href).text();
  assert.equal(JSON.parse(text).profile.id, first.id);
  await idle();

  press(card('Add a profile'), 'Import a profile file');
  await pick(null);
  press(card('Add a profile'), 'Import a profile file');
  await pick(new File(['hello'], 'x.json'));
  await bench.toasted('This is not a profile file (it is not JSON).');
  press(card('Add a profile'), 'Import a profile file');
  await pick(new File([text], 'me442.profile.json'));
  await until(() => result());
  assert.equal(result().querySelector('h2').textContent, `Imported "${first.name} (2)"`);
  assert.ok(result().textContent.includes(`A profile named "${first.name}" was here already`));
  assert.equal(committed().activate, false);
  assert.equal((await call('GET', '/api/profiles')).profiles.length, 4);
  await idle();

  // Without a DBC, and with a name the dashboard does not take.
  const bare = JSON.parse(text);
  bare.dbc = null;
  bare.profile.id = 'Not An Id';
  bare.profile.name = 'x'.repeat(65);
  press(card('Add a profile'), 'Import a profile file');
  await pick(new File([JSON.stringify(bare)], 'x.json'));
  await until(() => sent('profile.json')?.id.startsWith('xxx'));
  await idle();
  assert.equal(sent('profile.json').name, sent('profile.json').id);
  assert.equal(sent('profile.json').source, undefined);
  press(result(), 'Close');
  assert.equal(result(), null);
  press(card('Add a profile'), 'Import a profile file');
  await pick(new File([text], 'x.json'));
  await until(() => result());
  await idle();
  press(result(), 'Use this profile');
  await until(() => dash.asked('POST /api/profiles/active').length);
  await idle();
});

// ---- from a DBC --------------------------------------------------------------------------------------

test('a DBC from the phone becomes the active profile', async () => {
  await bench.open(profiles);
  const add = () => card('Add a profile');
  press(add(), 'Upload a DBC file');
  await pick(null);
  press(add(), 'Upload a DBC file');
  await pick(new File(['no signals'], 'x.dbc'));
  await bench.toasted('This file has no CAN signals. Is it a DBC file?');

  press(add(), 'Upload a DBC file');
  await pick(new File([dbc('ME1_4.dbc')], 'ME1_4.dbc'));
  let q = await bench.dialog();
  assert.match(q.textContent, /ME1_4\.dbc: \d+ signals in \d+ messages\./);
  press(q, 'Cancel');
  await wait(5);
  press(add(), 'Upload a DBC file');
  await pick(new File([dbc('ME1_4.dbc')], 'ME1_4.dbc'));
  q = await bench.dialog();
  enter(q.querySelector('input'), ' ');
  press(q, 'Make the profile');
  assert.ok(hasText(q, 'p', 'Give the profile a name.'));
  enter(q.querySelector('input'), 'My ME442');
  press(q, 'Make the profile');
  await until(() => view.querySelector('.banner-info')?.textContent.startsWith('Sending'), 'the progress');
  await until(() => result(), 'the result');
  await idle();
  assert.equal(result().querySelector('h2').textContent, '"My ME442" is active');
  assert.ok(result().classList.contains('ok'));
  assert.ok(hasText(result(), 'li', /^RPM ← RPM \(ME1_1, 0x300\) now \d+/));
  assert.equal(committed().id, 'my_me442');
  assert.equal(committed().activate, true);
  assert.equal(committed().files[0], 'source.dbc', 'the largest first');
  press(result(), 'Live values');
  assert.deepEqual(bench.navigated, ['live']);
  press(result(), 'Advanced');
  assert.equal(adv().open, true);
  assert.equal(adv().scrolledTo, 1);
});

test('a DBC of another ECU: the page says that nothing of it is on the bus', async () => {
  // The screen lacks a value the new profile has: it is added.
  const screen = await call('GET', '/api/screen');
  await call('PUT', '/api/screen', { ...screen.config, values: [{ key: 'rpm' }] });
  await busAlive();
  await bench.open(profiles);
  press(card('Add a profile'), 'Upload a DBC file');
  await pick(new File([dbc(EMU)], EMU));
  press(await bench.dialog(), 'Make the profile');
  await until(() => result(), 'the result');
  assert.ok(result().classList.contains('warn'));
  assert.ok(hasText(result(), 'p', /^Added to the screen's value list: .*CLT/));
  assert.ok((await call('GET', '/api/screen')).config.values.length > 5);
});

test('signals that are not on the bus, or cannot be what their name says', async () => {
  const text = `VERSION "2"
BU_: ECU
BO_ 768 ME1_1: 8 ECU
 SG_ RPM : 0|16@1+ (1,0) [0|12000] "RPM" ECU
BO_ 100 Extra: 8 ECU
 SG_ CLT : 0|16@1+ (0.1,0) [0|150] "deg C" ECU
 SG_ TPS : 16|1@1+ (1,0) [0|1] "" ECU
 SG_ Page m1 : 24|8@1+ (1,0) [0|255] "" ECU
`;
  await busAlive();
  await bench.open(profiles);
  dash.answers['PUT /api/screen'] = { status: 500 };
  dash.answers['GET /api/catalog'] = { status: 500 };
  press(card('Add a profile'), 'Upload a DBC file');
  await pick(new File([text], 'small.dbc'));
  press(await bench.dialog(), 'Make the profile');
  await until(() => result(), 'the result');
  assert.ok(hasText(result(), 'summary', 'Not on the bus now'));
  assert.ok(hasText(result(), 'li', 'CLT ← CLT (Extra, 0x064)'));
  assert.ok(hasText(result(), 'summary', 'Skipped (1)'));
  assert.ok(hasText(result(), 'li', 'TPS: TPS (Extra): a single bit'));
  assert.ok(hasText(result(), 'summary', /^Notes on the file \(1\)$/));
});

// A DBC with doubts: a temperature without a unit, two oil pressures, a MAP in a message of limits, a damaged line.
const DOUBTS = `VERSION "1"
BU_: ECU
BO_ 768 ME1_1: 8 ECU
 SG_ RPM : 0|16@1+ (1,0) [0|0] "rpm" ECU
BO_ 100 Extra: 8 ECU
 SG_ CLT : 0|16@1- (0.1,0) [0|0] "" ECU
 SG_ Oil_P : 16|16@1+ (0.1,0) [0|0] "kPa" ECU
 SG_ Broken : 32;16@1+ (0.1,0) [0|0] "kPa" ECU
BO_ 101 Extra_2: 8 ECU
 SG_ Oil_P : 16|16@1+ (1,0) [0|0] "psi" ECU
BO_ 102 Limits: 8 ECU
 SG_ MAP : 0|16@1+ (0.1,0) [0|0] "kPa" ECU
`;
const upload = async (text, name = 'doubts.dbc') => {
  press(card('Add a profile'), 'Upload a DBC file');
  await pick(new File([text], name));
};
const doubts = () => result().querySelector('.doubts');
const doubt = (title) => doubts().querySelectorAll('.item').find((i) => i.querySelector('.title').textContent.includes(title));
const chosen = (el) => el.querySelectorAll('button').filter((b) => b.getAttribute('aria-pressed') === 'true').map((b) => b.textContent);

test('what the automatic mapping is not sure of is left to the user, who chooses and saves', async () => {
  const screen = await call('GET', '/api/screen');
  await call('PUT', '/api/screen', { ...screen.config, values: [{ key: 'rpm' }] });
  dash.answers['GET /api/frames'] = { json: { frames: [
    { id: 768, ext: false, n: 9, dlc: 8, data: 'b80b000000000000', age: 5 }, { id: 100, ext: false, n: 9, dlc: 8, data: '4007a00f00000000', age: 5 },
    { id: 101, ext: false, n: 9, dlc: 8, data: '00003a0000000000', age: 5 }, { id: 102, ext: false, n: 9, dlc: 8, data: 'e803000000000000', age: 5 },
  ] } };
  await bench.open(profiles);
  await upload(DOUBTS);
  const q = await bench.dialog();
  assert.match(q.textContent, /4 signals|5 signals/);
  assert.match(q.textContent, /Line 8 could not be read and is skipped\./);
  press(q, 'Make the profile');
  await until(() => result(), 'the result');
  await idle();
  // The profile is in use, with what is certain only.
  assert.deepEqual(Object.keys(sent('mapping.json').channels), ['rpm']);
  assert.equal(committed().activate, true);
  assert.ok(result().classList.contains('warn'));
  assert.equal(result().scrolledTo, 1, 'the questions come into view');
  assert.ok(hasText(result(), 'p', /^1 channel mapped · 3 to choose yourself/));
  assert.ok(hasText(result(), 'p', 'Line 8 could not be read and is skipped.'));
  assert.ok(hasText(doubts(), 'h3', 'Choose yourself (3)'));
  assert.equal(savebar().hidden, true, 'nothing to save yet');

  // 185.6 can only be °F: 185.6 °C and K are no coolant.
  const clt = () => doubt('(CLT)');
  assert.ok(hasText(clt(), 'p', 'The file gives no unit.'));
  assert.deepEqual(clt().querySelectorAll('button').map((b) => b.textContent), ['Use it in °F · now 85 °C', 'None: do not show CLT']);
  press(clt(), /°F/);
  await until(() => chosen(clt()).length, 'the choice');
  assert.deepEqual(chosen(clt()), ['Use it in °F · now 85 °C']);
  assert.ok(hasText(doubts(), 'h3', 'Choose yourself (2)'));
  assert.equal(savebar().hidden, false);

  const oil = () => doubt('(Oil P)');
  assert.ok(hasText(oil(), 'p', '2 signals can be this.'));
  assert.equal(oil().querySelectorAll('.candidate').length, 2);
  press(oil().querySelectorAll('.candidate').find((c) => c.textContent.includes('Extra_2')), /^Use this signal/);
  press(doubt('(MAP)'), /^None/);
  assert.deepEqual(chosen(doubt('(MAP)')), ['None: do not show MAP']);
  assert.ok(hasText(doubts(), 'h3', 'Chosen by you'));

  await save();
  const { channels, overrides } = sent('mapping.json');
  assert.deepEqual([channels.clt.signal, channels.clt.auto, channels.clt.convert.from], ['CLT', false, '°F']);
  assert.deepEqual(overrides, [{ msg: 100, ext: false, signal: 'CLT', set: { unit: '°F' } }]);
  assert.deepEqual([channels.oil_press.msg, channels.oil_press.convert.from, channels.map], [101, 'psi', null]);
  await until(() => hasText(result(), 'p', "Added to the screen's value list: CLT, Oil P."), 'the values on the screen');
  assert.deepEqual((await call('GET', '/api/screen')).config.values.map((v) => v.key), ['rpm', 'clt', 'oil_press']);
  assert.deepEqual(chosen(clt()), ['Use it in °F · now 85 °C'], 'still there after saving');
});

test('without choosing, a channel in doubt is not shown, and can be chosen later', async () => {
  dash.answers['GET /api/frames'] = { json: { frames: [] } };
  await bench.open(profiles);
  await upload(DOUBTS);
  press(await bench.dialog(), 'Make the profile');
  await until(() => result(), 'the result');
  await idle();
  assert.equal(profiles.isDirty(), false);
  press(result(), 'Close');
  assert.equal(result(), null);

  adv().open = true;
  await until(() => hasText(adv(), 'h3', 'Channels'), 'Advanced');
  assert.ok(row('CLT').querySelector('.title').textContent.includes('choose'));
  assert.ok(hasText(row('CLT'), 'div', 'Not shown: tap to choose its signal'));
  assert.ok(!row('RPM').querySelector('.title').textContent.includes('choose'));
  // Saving something else leaves it as it is: in doubt, and not switched off.
  enter(control(row('RPM'), 'Conversion factor'), '2');
  await save();
  assert.deepEqual([sent('mapping.json').channels.rpm.convert.scale, 'clt' in sent('mapping.json').channels], [2, false]);

  press(row('Oil P'), 'Choose automatically');
  await bench.toasted('Which signal is Oil P is not certain. Choose it yourself.');
  assert.equal(profiles.isDirty(), false);
  assert.deepEqual(row('CLT').querySelectorAll('.candidate button').map((b) => b.textContent), ['Use it in °C', 'Use it in °F', 'Use it in K']);
  press(row('CLT'), 'Use it in K');
  assert.deepEqual(chosen(row('CLT')), ['Use it in K'], 'it stays, to change it');
  press(row('CLT'), 'Use it in °C');
  assert.deepEqual([draft().mapping.channels.clt.convert, draft().mapping.overrides[0].set], [null, { unit: '°C' }]);
  row('RPM');
  assert.ok(!row('CLT').querySelector('.title').textContent.includes('choose'));

  // Mapping again keeps a choice where the page still does not know better.
  press(row('Oil P').querySelectorAll('.candidate')[1], /^Use this signal/);
  press(adv(), 'Map all channels again');
  press(await bench.dialog(), 'Map again');
  await bench.toasted('2 channels mapped · 2 to choose yourself.');
  const { channels } = draft().mapping;
  assert.deepEqual([channels.clt.auto, channels.oil_press.msg, channels.oil_press.auto, 'map' in channels], [true, 101, false, false]);
});

test('a text from a DBC stays a text', async () => {
  const evil = '<img/src=x/onerror=alert(1)>';
  dash.answers['GET /api/frames'] = { json: { frames: [] } };
  await bench.open(profiles);
  await upload(`BO_ 1 ${evil}: 8 X\n SG_ CLT : 0|16@1+ (1,0) [0|0] "${evil}" X\n`, `${evil}.dbc`);
  press(await bench.dialog(), 'Make the profile');
  await until(() => result(), 'the result');
  assert.ok(doubt('(CLT)').textContent.includes(evil));
  assert.equal(view.querySelector('img'), null);
});

test('a new version of the DBC asks as well, but only for the profile that is in use', async () => {
  dash.answers['GET /api/frames'] = { json: { frames: [] } };
  await bench.open(profiles);
  const second = (await call('GET', '/api/profiles')).profiles[1];
  const text = dbc('ME1_4.dbc').toString('latin1');
  await upload(text, 'mine.dbc');
  press(await bench.dialog(), 'Make the profile');
  await until(() => result(), 'the profile');
  await idle();
  assert.equal(doubts(), null, 'nothing to ask');
  const changed = text.replace(/(SG_ CLT : [^"]*)"deg C"/, '$1"counts"');
  assert.notEqual(changed, text);
  press(actions('mine'), 'New version of the DBC…');
  await pick(new File([Buffer.from(changed, 'latin1')], 'ME1_5.dbc'));
  await until(() => doubts(), 'the result');
  await idle();
  assert.ok(hasText(result(), 'li', /^CLT: the unit of its signal CLT is another one\./));
  assert.equal(sent('mapping.json').channels.clt, undefined);
  press(doubt('(CLT)'), 'Use it in °C');
  await until(() => chosen(doubt('(CLT)')).length, 'the choice');
  assert.equal(draft().mapping.channels.clt.signal, 'CLT');
  await save();

  press(actions(second.name), 'Use this profile');
  await until(() => !result(), 'the other profile');
  await idle();
  press(actions('mine'), 'New version of the DBC…');
  await pick(new File([DOUBTS], 'other.dbc'));
  await until(() => result(), 'the result');
  assert.equal(doubts(), null);
  assert.ok(hasText(result(), 'p', /^Not certain, so not shown: .*Oil P.*under Advanced once the dashboard uses this profile\.$/));
});

test('a new version of the DBC keeps the mapping, and says what changed', async () => {
  await bench.open(profiles);
  const first = (await call('GET', '/api/profiles')).profiles[0];
  const text = dbc('ME1_4.dbc').toString('latin1');

  press(actions(first.name), 'New version of the DBC…');
  await pick(new File([dbc('ME1_4.dbc')], 'ME1_5.dbc'));
  await until(() => result(), 'the result');
  assert.equal(result().querySelector('h2').textContent, `"${first.name}" has the new DBC`);
  assert.ok(result().textContent.includes('Every signal the profile uses is the same as before.'));
  assert.equal(sent('profile.json').source.fileName, 'ME1_5.dbc');
  await idle();

  const changed = text.replace(/(SG_ RPM : \d+\|\d+@1\+ )\([^)]*\)/, '$1(0.5,0)');
  assert.notEqual(changed, text);
  press(actions(first.name), 'New version of the DBC…');
  await pick(new File([Buffer.from(changed, 'latin1')], 'ME1_6.dbc'));
  await until(() => result()?.textContent.includes('1 thing to know:'), 'what changed');
  assert.ok(result().classList.contains('warn'));
  assert.ok(hasText(result(), 'li', /^RPM: RPM is defined differently in the new DBC \(factor 1 → 0\.5\)/));
  await idle();

  // Not for the active profile: no look at the bus.
  const second = (await call('GET', '/api/profiles')).profiles[1];
  const looks = dash.asked('GET /api/frames').length;
  press(actions(second.name), 'New version of the DBC…');
  await pick(new File([dbc('Haltech_Broadcast_V2.dbc')], 'h.dbc'));
  await until(() => result()?.querySelector('h2').textContent.startsWith(`"${second.name}"`));
  assert.equal(dash.asked('GET /api/frames').length, looks);
  press(actions(second.name), 'New version of the DBC…');
  await pick(null);
});

test('a profile without a DBC starts empty, with Advanced open', async () => {
  await bench.open(profiles);
  press(card('Add a profile'), 'Start without a DBC');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  press(card('Add a profile'), 'Start without a DBC');
  press(await bench.dialog(), 'Make the profile');
  await until(() => result(), 'the result');
  assert.equal(result().querySelector('h2').textContent, '"My ECU" is active');
  assert.ok(hasText(list(), 'button', 'Add a DBC…') || actions('My ECU').textContent.includes('Add a DBC…'));
  assert.equal(adv().open, true);
  await until(() => hasText(adv(), 'button', 'Add a signal'));
});

test('another phone changes the profile while the list is still on its way', async () => {
  const go = bench.hold('GET /api/profiles');
  const opened = bench.open(profiles);
  await until(() => dash.asked('GET /api/profiles').length, 'the request');
  bench.live.say({ pg: 1 });
  bench.live.say({ pg: 2 });
  go();
  await opened;
  const asked = dash.asked('GET /api/profiles').length;
  bench.live.say({ pg: 2 });
  await until(() => dash.asked('GET /api/profiles').length > asked, 'the list of now');
});

test('a profile that another phone made meanwhile is not replaced by one with the same name', async () => {
  await bench.open(profiles);
  const put = (name, body) => call('PUT', `/api/profiles/file?id=my_ecu&name=${name}`, body);
  await put('profile.json', { schema: 1, id: 'my_ecu', name: 'My ECU' });
  await put('mapping.json', { schema: 1, channels: {} });
  await put('signals.json', { schema: 1, messages: [] });
  await call('POST', '/api/profiles/commit', { id: 'my_ecu', files: ['profile.json', 'mapping.json', 'signals.json'] });
  press(card('Add a profile'), 'Start without a DBC');
  press(await bench.dialog(), 'Make the profile');
  await until(() => result(), 'the result');
  const { profiles: all, active } = await call('GET', '/api/profiles');
  assert.ok(all.some((p) => p.id === 'my_ecu'));
  assert.notEqual(active, 'my_ecu');
  assert.equal(all.filter((p) => p.id.startsWith('my_ecu')).length, 2);
});

// ---- Advanced ----------------------------------------------------------------------------------------

async function openAdvanced() {
  await bench.open(profiles);
  adv().open = true;
  await until(() => hasText(adv(), 'h3', 'Channels'), 'Advanced');
}
const draft = () => JSON.parse(sessionStorage.getItem('draft.profile-advanced'))?.draft;
// The row of a channel, correction or own signal; opened.
function row(title) {
  const item = () => adv().querySelectorAll('.item').find((i) => i.querySelector('.title').textContent.startsWith(title));
  if (!item()) throw new Error(`No row ${title}`);
  if (item().querySelector('button[aria-expanded]')?.getAttribute('aria-expanded') === 'false') item().querySelector('button').click();
  return item();
}
async function save() {
  const n = dash.asked('POST /api/profiles/commit').length;
  press(savebar(), 'Save');
  await until(() => dash.asked('POST /api/profiles/commit').length > n && savebar().hidden && hasText(adv(), 'h3', 'Channels'), 'the save');
}

test('Advanced: another signal for a channel, with a conversion, and the live values', async () => {
  await openAdvanced();
  assert.equal(profiles.isDirty(), false);
  assert.equal(await profiles.canLeave(), true);
  const select = () => control(row('IAT'), 'Signal');
  const clt = byText(select(), 'option', /^CLT/).value;
  enter(select(), clt);
  assert.equal(draft().mapping.channels.iat.signal, 'CLT');
  assert.equal(draft().mapping.channels.iat.auto, false);
  assert.ok(row('IAT').textContent.includes('by hand'));
  assert.ok(row('IAT').textContent.includes('changed'));
  assert.equal(profiles.isDirty(), true);
  const all = await call('GET', '/api/catalog');
  await until(() => {
    bench.live.say({ pg: all.pg, v: all.values.map(() => 77) });
    return row('CLT').textContent.includes('77');
  }, 'the live values');
  assert.ok(row('IAT').textContent.includes('after Save') && !row('IAT').textContent.includes('77'), 'not the value of the old signal');

  enter(control(row('IAT'), 'Conversion factor'), '0');
  assert.equal(control(row('IAT'), 'Conversion factor').getAttribute('aria-invalid'), 'true');
  const commits = dash.asked('POST /api/profiles/commit').length;
  press(savebar(), 'Save');
  await bench.toasted('Not saved: a field has something in it that cannot be used.');
  assert.equal(dash.asked('POST /api/profiles/commit').length, commits);
  await bench.toasted('The factor must be a number other than 0.');
  enter(control(row('IAT'), 'Conversion offset'), 'x');
  await bench.toasted('The offset must be a number.');
  enter(control(row('IAT'), 'Conversion factor'), '1.8');
  enter(control(row('IAT'), 'Conversion offset'), '32');
  assert.deepEqual(draft().mapping.channels.iat.convert, { from: 'deg C', to: '°C', scale: 1.8, offset: 32 });
  enter(control(row('IAT'), 'Conversion offset'), '0');
  enter(control(row('IAT'), 'Conversion factor'), '1');
  assert.equal(draft().mapping.channels.iat.convert, null);

  press(row('IAT'), 'Choose automatically');
  await until(() => (draft()?.mapping.channels.iat.signal ?? 'IAT') === 'IAT', 'the choice');
  enter(select(), '');
  assert.equal(draft().mapping.channels.iat, null);
  assert.ok(row('IAT').textContent.includes('Not shown'));

  const cat = await call('GET', '/api/catalog');
  await until(() => {
    bench.live.say({ pg: cat.pg, v: cat.values.map((v) => (v.key === 'rpm' ? 2000 : null)) });
    return row('RPM').textContent.includes('2000');
  });
  assert.ok(row('CLT').textContent.includes('--'));
  await save();
  assert.equal(sent('mapping.json').channels.iat, null);
  assert.deepEqual(committed().files, ['mapping.json']);
  await bench.toasted('Saved. The dashboard uses it now.');
  assert.equal(profiles.isDirty(), false);
});

test('Advanced: the live values need a catalog; a channel without any signal', async () => {
  await openAdvanced();
  dash.answers['GET /api/catalog'] = { status: 500, bytes: 'x' };
  bench.live.say({ v: [2000] });
  bench.live.say({ t: 'other' });
  await wait(20);
  assert.ok(row('RPM').textContent.includes('--'));
  delete dash.answers['GET /api/catalog'];
  const { pg, values } = await call('GET', '/api/catalog');
  await until(() => {
    bench.live.say({ pg, v: values.map((v) => (v.key === 'rpm' ? 2000 : null)) });
    return row('RPM').textContent.includes('2000');
  }, 'the values, once the catalog comes');
  press(row('EGT'), 'Choose automatically');
  await until(() => draft()?.mapping.channels.egt1 || bench.toasts.some(([t]) => /looks like EGT/.test(t)), 'the answer');
});

test('Advanced: correct a signal, and put it back', async () => {
  await openAdvanced();
  const key = byText(adv(), 'option', /^CLT \[deg C\]/).value;
  const picker = () => control(adv(), 'Correct a signal');
  enter(picker(), key);
  const c = () => adv().querySelectorAll('.item').filter((i) => i.querySelector('.title').textContent.startsWith('CLT')).at(-1);
  assert.ok(c().textContent.includes('no changes yet'));
  const set = () => draft().mapping.overrides[0]?.set;

  for (const [label, bad, why] of [
    ['Start bit', '64', 'The start bit is 0 to 63.'], ['Length (bits)', '65', 'The length is 1 to 64 bits.'],
    ['Factor', '0', 'The factor must be a number other than 0.'], ['Offset', '', 'The offset must be a number.'],
    ['CAN ID', '0x800', 'A standard CAN ID is 0 to 0x7FF (tick "extended" for a longer one).'],
  ]) {
    enter(control(c(), label), bad);
    await bench.toasted(why);
  }
  assert.equal(savebar().hidden, true);
  enter(control(c(), 'Start bit'), '8');
  enter(control(c(), 'Length (bits)'), '12');
  enter(control(c(), 'Byte order'), 'motorola');
  enter(control(c(), 'Signed'), '0');
  enter(control(c(), 'Factor'), '0.5');
  enter(control(c(), 'Offset'), '-40');
  enter(control(c(), 'CAN ID'), '0x310');
  assert.deepEqual(set(), { start: 8, len: 12, order: 'motorola', signed: false, factor: 0.5, offset: -40, msg: 0x310, ext: false });
  control(c(), 'Extended (29-bit) ID').click();
  assert.equal(set().ext, true);
  enter(control(c(), 'CAN ID'), '0x20000000');
  await bench.toasted('An extended CAN ID is 0 to 0x1FFFFFFF.');
  control(c(), 'Extended (29-bit) ID').click();

  enter(control(c(), 'Unit'), 'deg F');
  await bench.toasted('CLT: the conversion follows the new unit.');
  assert.equal(draft().mapping.channels.clt.convert.from, 'deg F');
  const reset = (text) => c().querySelectorAll('.orig').find((o) => o.textContent.startsWith(text)).querySelector('button').click();
  reset('DBC: deg C');
  assert.equal(draft().mapping.channels.clt.convert, null);
  reset('DBC: 0x304');
  assert.equal(set().msg, undefined);
  assert.equal(set().ext, undefined);
  assert.ok(c().textContent.includes('start, len, order, signed, factor, offset'));
  enter(control(c(), 'Offset'), '0');
  assert.equal(set().offset, undefined, 'the same as in the DBC: no correction');
  enter(control(c(), 'Unit'), 'V');
  press(c(), 'Reset everything to the DBC');
  assert.equal(savebar().hidden, true);
  enter(picker(), '');
  assert.equal(adv().querySelectorAll('.item').filter((i) => i.querySelector('.title').textContent === 'CLT').length, 0);
});

test('Advanced: a correction of a signal that is gone can only be removed', async () => {
  const id = (await call('GET', '/api/profiles')).active;
  const mapping = await call('GET', `/api/profiles/file?id=${id}&name=mapping.json`);
  mapping.overrides = [{ msg: 5, ext: false, signal: 'Gone', set: { factor: 2 } }];
  mapping.channels.gear = { msg: 5, ext: false, signal: 'Gone', auto: false, convert: null };
  await fetch(`/api/profiles/file?id=${id}&name=mapping.json`, { method: 'PUT', headers: JSON_TYPE, body: JSON.stringify(mapping) });
  await call('POST', '/api/profiles/commit', { id, files: ['mapping.json'] });
  await openAdvanced();
  assert.ok(row('Gear').textContent.includes('This signal is not in the DBC any more: the value shows "--".'));
  assert.ok(row('Gone').textContent.includes('This signal is not in the DBC any more, so the correction does nothing.'));
  press(row('Gone'), 'Remove the correction');
  assert.deepEqual(draft().mapping.overrides, []);
});

test('Advanced: signals of your own', async () => {
  await openAdvanced();
  press(adv(), 'Add a signal');
  const own = () => row('New signal');
  press(own(), 'Add the signal');
  assert.ok(hasText(own(), 'p', 'Give the signal a name of letters, digits and _ (at most 64).'));
  const type = (label, value) => enter(control(own(), label), value);
  type('Name', 'Boost');
  type('CAN ID', '5F0h');
  type('Start bit', '8');
  type('Length (bits)', '8');
  type('Byte order', 'motorola');
  type('Sign', '1');
  type('Factor', '0.5');
  type('Offset', '');
  press(own(), 'Add the signal');
  assert.ok(hasText(own(), 'p', 'The offset must be a number.'));
  assert.equal(control(own(), 'Name').value, 'Boost', 'what was typed stays');
  type('Offset', '-100');
  type('Unit', 'kPa');
  press(own(), 'Add the signal');
  assert.ok(row('Boost').textContent.includes('0x5F0 · bit 8, 8 bits, Motorola, signed · × 0.5 + -100 kPa'));
  enter(control(row('MAP'), 'Signal'), '1520:Boost');
  assert.equal(draft().mapping.channels.map.signal, 'Boost');
  assert.ok(row('MAP').textContent.includes('Boost (own signal) · 0x5F0'));

  control(row('Boost'), 'Extended (29-bit) ID').click();
  enter(control(row('Boost'), 'Name'), 'Boost2');
  press(row('Boost'), 'Apply');
  assert.deepEqual([draft().mapping.manual[0].signal, draft().mapping.manual[0].ext], ['Boost2', true]);
  assert.equal(draft().mapping.channels.map.signal, 'Boost2', 'the channel follows the new name');
  press(row('Boost2'), 'Cancel');
  row('Boost2').querySelector('button').click();
  assert.ok(!hasText(adv(), 'button', 'Apply'), 'closed by a tap');
  await save();
  assert.equal(sent('mapping.json').manual.length, 1);
  press(row('Boost2'), 'Remove');
  assert.deepEqual(draft().mapping.manual, []);
  assert.equal(draft().mapping.channels.map, null);
});

test('Advanced: the speed of the CAN bus', async () => {
  await openAdvanced();
  press(adv(), '250');
  assert.ok(hasText(adv(), 'p', /^Only 250 kbit\/s\./));
  press(adv(), 'Auto');
  assert.ok(hasText(adv(), 'p', /starting with 250 kbit\/s\./));
  press(adv(), '1000');
  dash.answers['POST /api/profiles/commit'] = { status: 500, json: { error: 'The storage is full.' } };
  press(savebar(), 'Save');
  await bench.toasted('Not saved: The storage is full.');
  await until(() => hasText(savebar(), 'button', 'Save'));
  delete dash.answers['POST /api/profiles/commit'];
  await save();
  assert.deepEqual(sent('profile.json').can, { bitrate: 1000000, bitrateMode: 'fixed' });
  assert.ok(hasText(list(), 'div', / · CAN 1000 kbit\/s$/));

  press(adv(), 'Auto');
  dash.answers['POST /api/profiles/commit'] = { json: { ok: true, warnings: ['rpm: not found'], loaded: { problem: 'It is damaged.' } } };
  press(savebar(), 'Save');
  await bench.toasted('Saved. Note: rpm: not found It is damaged.');
});

test('Advanced: map all channels again', async () => {
  await busAlive();
  await openAdvanced();
  enter(control(row('IAT'), 'Signal'), '');
  press(adv(), 'Map all channels again');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  assert.equal(draft().mapping.channels.iat, null);
  press(adv(), 'Map all channels again');
  press(await bench.dialog(), 'Map again');
  await until(() => bench.toasts.some(([t]) => t.includes('Save to use it.')));
  const iat = draft().mapping.channels.iat;
  assert.deepEqual([iat.signal, iat.auto], ['IAT', true]);
});

test('Advanced: a corrected unit keeps its conversion when the channel is mapped again', async () => {
  await busAlive();
  await openAdvanced();
  const key = byText(adv(), 'option', /^CLT \[deg C\]/).value;
  enter(control(adv(), 'Correct a signal'), key);
  enter(control(adv().querySelectorAll('.item').filter((i) => i.querySelector('.title').textContent.startsWith('CLT')).at(-1), 'Unit'), 'deg F');
  const clt = () => draft().mapping.channels.clt;
  const fahrenheit = clt().convert;
  assert.equal(fahrenheit.from, 'deg F');

  enter(control(row('CLT'), 'Signal'), '');
  assert.equal(clt(), null);
  enter(control(row('CLT'), 'Signal'), key);
  assert.deepEqual([clt().auto, clt().convert], [false, fahrenheit], 'the signal chosen again');
  press(row('CLT'), 'Choose automatically');
  await until(() => clt().auto, 'the choice');
  assert.deepEqual([clt().auto, clt().convert], [true, fahrenheit], 'chosen automatically');
  press(adv(), 'Map all channels again');
  press(await bench.dialog(), 'Map again');
  await until(() => bench.toasts.some(([t]) => t.includes('Save to use it.')));
  assert.deepEqual([clt().auto, clt().convert], [true, fahrenheit], 'all channels mapped again');
});

test('Advanced: edits survive a reload, and are asked about before they go', async () => {
  await openAdvanced();
  press(adv(), '250');
  const leaving = profiles.canLeave();
  press(await bench.dialog(), 'Stay');
  assert.equal(await leaving, false);
  bench.leave();
  assert.equal(savebar(), null);
  assert.equal(profiles.isDirty(), false);
  await openAdvanced();
  assert.equal(profiles.isDirty(), true);
  assert.ok(hasText(adv(), 'p', /^Only 250 kbit\/s\./));

  const [first, second] = (await call('GET', '/api/profiles')).profiles;
  press(actions(second.name), 'Use this profile');
  press(await bench.dialog(), 'Cancel');
  press(actions(first.name), 'New version of the DBC…');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  assert.equal(profiles.isDirty(), true);
  press(savebar(), 'Discard');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  press(savebar(), 'Discard');
  press(await bench.dialog(), 'Discard');
  await until(() => savebar().hidden);
  assert.ok(hasText(adv(), 'p', /^Auto: /));

});

test('Advanced: edits of a profile that was changed elsewhere are kept, and asked about before they go over that', async () => {
  const file = async (name) => (await fetch(`/api/profiles/file?id=${(await call('GET', '/api/profiles')).active}&name=${name}`)).json();
  // Another phone puts the CAN speed on `kbps`.
  const elsewhere = async (kbps) => {
    const { active } = await call('GET', '/api/profiles');
    const profile = await file('profile.json');
    await fetch(`/api/profiles/file?id=${active}&name=profile.json`, {
      method: 'PUT', headers: JSON_TYPE, body: JSON.stringify({ ...profile, can: { bitrate: kbps * 1000, bitrateMode: 'fixed' } }),
    });
    await call('POST', '/api/profiles/commit', { id: active, files: ['profile.json'] });
    dash.requests.length = 0;
  };
  // While the page is open.
  await openAdvanced();
  press(adv(), '250');
  await elsewhere(1000);
  press(savebar(), 'Save');
  let question = await bench.dialog();
  assert.ok(question.textContent.includes('changed somewhere else'));
  press(question, 'Cancel');
  await until(() => !adv().inert);
  assert.equal(sent('profile.json'), undefined, 'nothing was saved');
  assert.equal(profiles.isDirty(), true);
  press(savebar(), 'Discard');
  press(await bench.dialog(), 'Discard');
  await until(() => savebar().hidden);
  assert.ok(hasText(adv(), 'p', /^Only 1000 kbit\/s\./), 'theirs');

  // While it was closed.
  press(adv(), '250');
  bench.leave();
  await elsewhere(500);
  await openAdvanced();
  assert.equal(profiles.isDirty(), true);
  assert.ok(hasText(adv(), 'p', /^Only 250 kbit\/s\./), 'still mine');
  press(savebar(), 'Save');
  question = await bench.dialog();
  press(question, 'Save mine');
  await until(() => savebar().hidden && !adv().inert, 'the save');
  assert.equal(sent('profile.json').can.bitrate, 250000);
  assert.equal(draft(), undefined);
});

test('Advanced: saving the CAN speed does not bring an old name back', async () => {
  await openAdvanced();
  const { active, profiles: [first] } = await call('GET', '/api/profiles');
  assert.equal(first.id, active);
  press(actions(first.name), 'Rename');
  const question = await bench.dialog();
  enter(question.querySelector('input'), 'My MX-5');
  press(question, 'Rename');
  await until(() => hasText(list(), 'div', /^My MX-5/), 'the new name');
  await idle();
  await until(() => hasText(adv(), 'button', '250'), 'the profile, read again');
  press(adv(), '250');
  await save();
  assert.equal(sent('profile.json').name, 'My MX-5');
  assert.equal(sent('profile.json').can.bitrate, 250000);
});

test('Advanced: a signal that is being filled in is not lost without a question', async () => {
  await openAdvanced();
  press(adv(), 'Add a signal');
  assert.equal(await profiles.canLeave(), true, 'nothing typed yet');
  enter(control(row('New signal'), 'Name'), 'Boost');
  row('MAP');  // something else is opened
  assert.ok(!hasText(adv(), 'div', 'New signal'));
  assert.equal(profiles.isDirty(), true);
  const leaving = profiles.canLeave();
  const question = await bench.dialog();
  assert.ok(question.textContent.includes('is not kept'));
  press(question, 'Stay');
  assert.equal(await leaving, false);
  press(adv(), 'Add a signal');
  assert.equal(control(row('New signal'), 'Name').value, 'Boost', 'as it was left');
  press(row('New signal'), 'Cancel');
  assert.equal(profiles.isDirty(), false);
});

test('Advanced: a new profile asks about unsaved changes first, and saving takes no edits', async () => {
  await openAdvanced();
  press(adv(), '250');
  for (const way of ['Upload a DBC file', 'Start without a DBC']) {
    press(card('Add a profile'), way);
    const q = await bench.dialog();
    assert.ok(q.textContent.includes('Discard your changes in Advanced?'), way);
    press(q, 'Cancel');
    await wait(5);
    assert.equal(profiles.isDirty(), true);
  }
  let inert;
  dash.answers['POST /api/profiles/commit'] = () => { inert = adv().inert; return null; };
  await save();
  assert.equal(inert, true);
  assert.equal(adv().inert, false);

  press(adv(), '500');
  press(card('Add a profile'), 'Start without a DBC');
  press(await bench.dialog(), 'Discard');
  press(await until(() => document.body.querySelectorAll('.overlay').find((o) => hasText(o, 'button', 'Make the profile'))), 'Make the profile');
  await until(() => result(), 'the result');
  assert.equal(profiles.isDirty(), false);
  assert.equal(draft(), undefined);
});

test('Advanced: a profile that cannot be read can be tried again', async () => {
  dash.answers['GET /api/profiles/file'] = { status: 500, json: { error: 'The storage is busy.' } };
  await bench.open(profiles);
  adv().open = true;
  await until(() => hasText(adv(), 'p', 'The profile could not be read: The storage is busy.'));
  delete dash.answers['GET /api/profiles/file'];
  press(adv(), 'Try again');
  await until(() => hasText(adv(), 'h3', 'Channels'));
});

test('Advanced: what is open follows another profile, and a new DBC', async () => {
  await openAdvanced();
  const [first, second] = (await call('GET', '/api/profiles')).profiles;
  press(actions(first.name), 'New version of the DBC…');
  await pick(new File([dbc('ME1_4.dbc')], 'ME1_4.dbc'));
  await until(() => result(), 'the result');
  await idle();
  await until(() => hasText(adv(), 'h3', 'Channels'));
  press(actions(second.name), 'Use this profile');
  await until(() => adv().textContent.startsWith(`Advanced: ${second.name}`) && hasText(adv(), 'h3', 'Channels'));
});

test('no active profile', async () => {
  const all = await call('GET', '/api/profiles');
  dash.answers['GET /api/profiles'] = { json: { ...all, profiles: all.profiles.map((p) => ({ ...p, active: false })) } };
  await bench.open(profiles);
  assert.ok(hasText(adv(), 'p', 'No active profile.'));
});
