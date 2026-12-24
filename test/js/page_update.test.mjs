// The Update tab (web/js/pages/update.js): a new version from GitHub or from a file, the two
// confirmations, and the result after the restart (pages/firmware_progress.js). The answers of the
// dashboard are given here, so every state of an update is seen; the page's timers run 10 times
// faster.

import assert from 'node:assert/strict';
import { resolveObjectURL } from 'node:buffer';
import { afterEach, beforeEach, test } from 'node:test';

import { byText, hasText, press, until, wait } from './fake_browser.mjs';
import { pageBench, startDashboard } from './mock_dashboard.mjs';
import * as update from '../../web/js/pages/update.js';
import { barFraction } from '../../web/js/model/firmware_steps.js';

const RELEASE = { version: '0.9.0', name: 'Better things', size: 1500000, newer: true, notes: '' };

let dash;
let bench;
let view;
let state;
let info;

beforeEach(async () => {
  dash = await startDashboard({ server: false });
  bench = pageBench(dash);
  ({ view } = bench);
  state = {
    version: '0.8.0', app: 'canchecked-screen', hw: 'esp32s3-16mb', chipId: 9, maxBytes: 4000000, running: 'app0', next: 'app1',
    uploading: false, pendingVerify: false, last: null, online: { internet: true, state: 'idle' },
  };
  info = {
    firmware: { version: '0.8.0', built: '2026-12-15', idf: 'v5.5', arduino: '3.3' },
    device: { chip: 'ESP32-S3', uptimeS: 3700, reset: 'powerOn', heapFree: 100000, heapMin: 90000, psramFree: 5000000, fsUsed: 1000, fsTotal: 2000 },
  };
  dash.answers = {
    'GET /api/update': () => ({ json: state }),
    'GET /api/info': () => ({ json: info }),
    'POST /api/update/check': { json: { ok: true } },
    'POST /api/update/install': { json: { ok: true } },
    'DELETE /api/update/last': { json: { ok: true } },
    'POST /api/restart': { json: { ok: true } },
  };
});
afterEach(async () => {
  await bench.close();
  dash.stop();
});

const result = () => view.children[0];
const crash = () => view.children[1];
const online = () => view.children[2];
const install = () => view.children[3];
const device = () => view.children[5];
const title = (card) => card.querySelector('h2').textContent;
const barWidth = (card) => card.querySelector('.progress').children[0].style.width;
const width = (way, step, part) => `${Math.round(barFraction(way, step, part) * 100)}%`;
const says = (card, text) => hasText(card, 'p', text);
// The power note is shown while an update lasts.
const powerNote = (card) => [...card.querySelectorAll('p')].some((p) => p.textContent.startsWith('Keep the ignition on') && p.offsetParent);

// The dashboard restarted into the firmware of the other slot, `version`: on trial.
function restarted(version) {
  Object.assign(state, { version, running: 'app1', next: 'app0', pendingVerify: true, previous: undefined });
  info.device.uptimeS = 3;
  info.firmware.version = version;
}
// It has proven itself.
function kept(from) {
  Object.assign(state, { pendingVerify: false, previous: { version: from }, last: { result: 'installed', from, version: state.version } });
}
// No message over the result: the card says how it went.
const noToastAfter = () => assert.ok(!bench.toasts.some(([t]) => t.startsWith('The dashboard runs')), bench.toasts.join(' / '));

// Opens the tab while the dashboard's online update is in `state`.
const openWith = (o) => {
  state.online = { internet: true, ...o };
  return bench.open(update);
};

// Answers the two questions before an install.
async function confirm() {
  const first = await bench.dialog();
  press(first, 'Continue');
  const second = await until(() => document.body.querySelectorAll('.overlay').find((o) => o !== first && o.textContent.includes('Keep the power on')));
  press(second, 'Start the update');
  return first.textContent;
}

// ---- a new version from GitHub -----------------------------------------------------------------------

test('what the dashboard knows about a new version', async () => {
  await openWith({ state: 'idle' });
  const says = async (o, text) => {
    bench.leave();
    await openWith(o);
    assert.ok(hasText(online(), 'p', text) || hasText(online(), 'div', text), `${o.state}: ${online().textContent}`);
  };
  assert.ok(hasText(online(), 'button', 'Check now'));
  await says({ state: 'idle', internet: false }, /^The dashboard has no internet now\./);
  assert.equal(byText(online(), 'a', 'Open Network').getAttribute('href') ?? byText(online(), 'a', 'Open Network').href, '#/network');
  await says({ state: 'checking' }, 'Looking for a new version on GitHub…');
  await says({ state: 'upToDate', latest: { version: '0.8.0' }, checkedAgoS: 5 }, 'You have the latest version (0.8.0). Checked just now.');
  await says({ state: 'upToDate', checkedAgoS: 600 }, 'You have the latest version. Checked 10 min ago.');
  await says({ state: 'noRelease', checkedAgoS: 7200 }, 'No release has been published yet. Checked 2 h ago.');
  await says({ state: 'noRelease', message: 'Nothing here.' }, 'Nothing here.');
  await says({ state: 'failed' }, 'That did not work.');
  await says({ state: 'failed', message: 'GitHub did not answer.' }, 'GitHub did not answer.');
  await says({ state: 'available', latest: RELEASE, internet: false }, /^The dashboard lost its internet connection\./);
  state.online = undefined;
  bench.leave();
  await bench.open(update);
  assert.ok(hasText(online(), 'a', 'Open Network'), 'firmware without online updates');
});

test('the notes of a release are shown as text, never as HTML', async () => {
  await openWith({
    state: 'available',
    latest: {
      ...RELEASE,
      notes: '# News\n\n### Small\n\nA **bold** and *thin* `code` [link](https://example.com/x)  \nnext <b>x</b>\n\n- one\n- two\n\n1. first\n\n```\nraw\n```\n\n---\n',
    },
  });
  assert.ok(hasText(online(), 'strong', 'Version 0.9.0 is available'));
  assert.ok(online().textContent.includes(' · Better things'));
  const md = online().querySelector('.md');
  for (const tag of ['h3', 'h4', 'p', 'strong', 'em', 'code', 'a', 'br', 'ul', 'ol', 'pre', 'hr']) {
    assert.ok(md.querySelector(tag), tag);
  }
  assert.equal(md.querySelector('a').rel, 'noopener noreferrer');
  assert.equal(md.querySelector('b'), null);
  assert.ok(md.textContent.includes('<b>x</b>'));
});

test('"What is new" stays open while the page looks again', async () => {
  await openWith({ state: 'available', latest: { ...RELEASE, notes: 'Text' } });
  const notes = () => online().querySelector('.notes');
  assert.equal(notes().open, false);
  const first = notes();
  first.open = true;
  const button = byText(online(), 'button', `Install ${RELEASE.version}`);
  const asked = dash.asked('GET /api/update').length;
  await until(() => dash.asked('GET /api/update').length > asked, 'the page to look again');
  await wait(50);
  assert.equal(notes(), first, 'nothing looks different, so nothing is made again');
  assert.equal(byText(online(), 'button', `Install ${RELEASE.version}`), button, 'a tap that has this moment in it still works');
  state.online = { ...state.online, latest: { ...RELEASE, notes: 'Text', name: 'Another name' } };
  await until(() => notes() && notes() !== first, 'the card to be drawn again');
  assert.equal(notes().open, true);
});

test('look for a new version', async () => {
  await openWith({ state: 'idle' });
  dash.answers['POST /api/update/check'] = { status: 409, json: { error: 'Already checking.' } };
  press(online(), 'Check now');
  await bench.toasted('Already checking.');
  dash.answers['POST /api/update/check'] = { json: { ok: true } };
  press(online(), 'Check now');
  await until(() => hasText(online(), 'p', 'Looking for a new version on GitHub…'));
  state.online = { internet: true, state: 'checking' };
  const asked = dash.asked('GET /api/update').length;
  await until(() => dash.asked('GET /api/update').length > asked + 1);
  dash.offline = true;
  await wait(120);
  assert.ok(hasText(online(), 'p', 'Looking for a new version on GitHub…'), 'no answer: still looking');
  dash.offline = false;
  state.online = { internet: true, state: 'available', latest: RELEASE };
  await until(() => hasText(online(), 'button', 'Install 0.9.0'));
});

test('install a release: progress, the restart and the new version', async () => {
  await openWith({ state: 'available', latest: RELEASE });
  press(online(), 'Install 0.9.0');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  assert.equal(dash.asked('POST /api/update/install').length, 0);
  press(online(), 'Install 0.9.0');
  const question = await confirm();
  assert.ok(question.includes('The dashboard now runs 0.8.0. It downloads the new version from GitHub, installs it and restarts.'));
  state.online = { internet: true, state: 'downloading', latest: RELEASE };
  await until(() => title(online()) === 'Installing 0.9.0');
  assert.deepEqual(dash.asked('POST /api/update/install')[0].body, { version: '0.9.0' });
  assert.equal(install().hidden, true, 'one update at a time');

  state.online = { internet: true, state: 'downloading', latest: RELEASE, total: 1000, received: 250 };
  await until(() => hasText(online(), 'p', /^Downloading… 25% \(250 B of /));
  assert.equal(barWidth(online()), width('online', 'send', 0.25));
  state.online.retrying = true;
  await until(() => hasText(online(), 'p', /^The connection to GitHub dropped at 25% .*\. Trying again/));
  state.online.retrying = false;
  dash.offline = true;
  await wait(250);
  assert.equal(title(online()), 'Installing 0.9.0', 'no answer halfway: it goes on');
  dash.offline = false;
  state.online.received = 1000;
  await until(() => hasText(online(), 'p', 'Checking and installing…'));
  dash.offline = true;  // it restarts
  await until(() => says(online(), 'Restarting…'));
  assert.equal(title(online()), 'Installing 0.9.0', 'the same card, from the download to the end');
  assert.ok(online().textContent.includes("Keep the ignition on and don't disconnect power."));
  await wait(50);
  restarted('0.9.0');
  state.online = { internet: true, state: 'upToDate' };
  dash.offline = false;
  await until(() => says(online(), /^Trying it out: it is kept once it has run normally/));
  const trying = parseInt(barWidth(online()), 10);
  assert.ok(trying >= 80 && trying < 100, `the bar at ${trying}%`);
  kept('0.8.0');
  await until(() => says(online(), 'Done: the dashboard runs 0.9.0.'));
  assert.equal(barWidth(online()), '100%');
  await until(() => hasText(result(), 'div', /^Updated from 0\.8\.0 to 0\.9\.0\. It runs normally\./));
  assert.equal(install().hidden, false);
  assert.ok(!hasText(result(), 'div', /being tried out/));
  noToastAfter();
});

test('the dashboard restarted into the new version between two looks', async () => {
  await openWith({ state: 'available', latest: RELEASE });
  press(online(), 'Install 0.9.0');
  state.online = { internet: true, state: 'downloading', latest: RELEASE };
  await confirm();
  await until(() => title(online()) === 'Installing 0.9.0');
  restarted('0.9.0');
  kept('0.8.0');
  state.online = { internet: false, state: 'idle' };
  await until(() => says(online(), 'Done: the dashboard runs 0.9.0.'));
  assert.ok(!bench.toasts.some(([t]) => t.startsWith('Not installed')));
});

test('a release that the dashboard cannot check is not installed', async () => {
  const problem = 'GitHub lists no SHA-256 for the firmware of version 0.9.0.';
  await openWith({ state: 'available', latest: { ...RELEASE, sha256: false, problem } });
  assert.ok(hasText(online(), 'strong', 'Version 0.9.0 is available'));
  assert.equal(online().querySelector('.banner-warn').textContent,
    `${problem} Check again later, or install a firmware file yourself, below.`);
  assert.ok(!hasText(online(), 'button', 'Install 0.9.0'));
  assert.ok(hasText(online(), 'button', 'Check again'));
  assert.ok(hasText(install(), 'button', 'Choose file'));
});

test('a download that fails, and an install that is refused', async () => {
  await openWith({ state: 'available', latest: RELEASE });
  dash.answers['POST /api/update/install'] = { status: 409, json: { error: 'Check again.' } };
  press(online(), 'Install 0.9.0');
  await confirm();
  await bench.toasted('Not installed: Check again.');
  dash.answers['POST /api/update/install'] = { json: { ok: true } };
  press(online(), 'Install 0.9.0');
  state.online = { internet: true, state: 'failed', message: 'The file is damaged.' };
  await confirm();
  await bench.toasted('Not installed: The file is damaged.');
  assert.equal(install().hidden, false);
  assert.ok(hasText(online(), 'button', 'Try again'));
});

test('opened while it downloads: the page follows it; and a dashboard that does not come back', async () => {
  await openWith({ state: 'installed', latest: RELEASE });
  await until(() => says(online(), 'Restarting…'));
  assert.equal(title(online()), 'Installing 0.9.0');
  dash.offline = true;
  // 60 looks, 2 s apart: 12 s here, so the clock is moved on instead.
  const real = globalThis.setTimeout;
  globalThis.setTimeout = (fn) => real(fn, 0);
  try {
    await until(() => hasText(online(), 'div', 'The dashboard did not come back. Reconnect to its Wi-Fi and reload this page.'), 'giving up', 15000);
  } finally {
    globalThis.setTimeout = real;
  }
  assert.equal(title(online()), 'Updates from the internet');
  assert.equal(install().hidden, false);
});

// ---- from a file -------------------------------------------------------------------------------------

// A firmware file as the page checks it (see firmware.test.mjs).
function firmware(version, name = 'firmware.bin') {
  const b = new Uint8Array(4096);
  b.set([0xe9], 0);
  b.set([9, 0], 12);
  b.set([0x32, 0x54, 0xcd, 0xab], 32);
  b.set(new TextEncoder().encode(`#CANDASH-FW#app=canchecked-screen;hw=esp32s3-16mb;ver=${version};`), 1000);
  return new File([b], name);
}
async function choose(file) {
  const input = install().querySelector('input');
  input.files = file ? [file] : [];
  input.fire('change');
  if (file) await until(() => hasText(install(), 'div', file.name));
}

test('Install a file says where firmware.bin is: the releases of the repository the firmware names', async () => {
  state.online.repo = 'Hyla15/canchecked-screen';
  await bench.open(update);
  await until(() => hasText(install(), 'a', 'Releases on GitHub'));
  const link = byText(install(), 'a', 'Releases on GitHub');
  assert.equal(link.href, 'https://github.com/Hyla15/canchecked-screen/releases/latest');
  assert.equal(link.target, '_blank');
  assert.equal(link.rel, 'noopener noreferrer');
  assert.ok(hasText(install(), 'p', /github\.com\/Hyla15\/canchecked-screen\/releases\./));
  // Without a repository, or with something that is none, there is no link.
  for (const repo of [undefined, 'javascript:alert(1)//x', 'a/b/c']) {
    state.online.repo = repo;
    const looked = dash.asked('GET /api/update').length;
    await until(() => dash.asked('GET /api/update').length > looked + 1);
    await until(() => !hasText(install(), 'a', 'Releases on GitHub'), `no link for ${repo}`);
    assert.ok(!hasText(install(), 'p', /github\.com/));
    assert.ok(hasText(install(), 'button', 'Choose file'));
  }
});

test('Install a file: on another network only the way to the dashboard\'s own Wi-Fi', async () => {
  state.ownWifi = false;
  state.online.repo = 'Hyla15/canchecked-screen';
  state.previous = { version: '0.7.0' };
  await bench.open(update);
  await until(() => hasText(install(), 'p', /^A file can only be installed on the dashboard's own Wi-Fi/));
  assert.ok(hasText(install(), 'p', /open http:\/\/192\.168\.4\.1\/\. Installing from the internet, above, works from here\.$/));
  assert.ok(!hasText(install(), 'button', 'Choose file'));
  assert.ok(hasText(install(), 'a', 'Releases on GitHub'), 'to download it, for later');
  assert.ok(hasText(install(), 'button', 'Go back to 0.7.0'), 'the firmware that is on it already');
  // Back on the own Wi-Fi.
  state.ownWifi = true;
  await until(() => hasText(install(), 'button', 'Choose file'));
  assert.ok(hasText(install(), 'p', /^No internet in the car\?/));
});

test('a file is checked before it can be installed', async () => {
  await bench.open(update);
  await choose(null);
  assert.ok(hasText(install(), 'button', 'Choose file'));
  await choose(new File(['hello'], 'photo.jpg'));
  assert.ok(install().querySelector('.banner-bad'));
  assert.ok(!hasText(install(), 'button', 'Install'));
  assert.ok(hasText(install(), 'button', 'Choose another file'));
  state.maxBytes = 1000;
  await until(() => dash.asked('GET /api/update').length > 1);
  await wait(20);
  await choose(firmware('0.9.0', 'large.bin'));
  assert.ok(hasText(install(), 'div', /^The file is .*; the dashboard has room for /));
  state.maxBytes = 0;
  const looked = dash.asked('GET /api/update').length;
  await until(() => dash.asked('GET /api/update').length > looked + 1);
  for (const [version, kind, text] of [['0.9.0', 'banner-ok', 'newer than'], ['0.8.0', 'banner-warn', 'the same as'], ['0.7.0', 'banner-warn', 'older than']]) {
    await choose(firmware(version, `${version}.bin`));
    assert.ok(hasText(install().querySelector(`.${kind}`).parentNode, 'div', `Dashboard firmware ${version}, ${text} the running 0.8.0.`));
  }
  press(install(), 'Install');
  const q = await bench.dialog();
  assert.ok(q.textContent.includes('This version is OLDER.'));
  press(q, 'Cancel');
});

test('install a file', async () => {
  await bench.open(update);
  await choose(firmware('0.8.0'));
  dash.answers['POST /api/update'] = { status: 400, json: { error: 'The file is damaged.' } };
  press(install(), 'Install');
  assert.ok((await confirm()).includes('This is the same version. It installs the file and restarts.'));
  await bench.toasted('Not installed: The file is damaged.');

  let sent;
  dash.answers['POST /api/update'] = (request) => {
    sent = request;
    assert.equal(title(install()), 'Installing 0.8.0');
    return { json: { ok: true, version: '0.8.0', restartInMs: 1500 } };
  };
  press(install(), 'Install');
  await confirm();
  await until(() => says(install(), 'Restarting…'));
  assert.equal(title(install()), 'Installing 0.8.0');
  assert.equal(sent.body.length, 4096);
  const restarting = parseInt(barWidth(install()), 10);
  assert.ok(restarting >= 70 && restarting < 80, `the bar at ${restarting}%`);
  restarted('0.8.0');
  await until(() => says(install(), /^Trying it out/));
  kept('0.8.0');
  await until(() => says(install(), 'Done: the dashboard runs 0.8.0.'));
  await until(() => title(install()) === 'Install a file');
  assert.ok(hasText(install(), 'button', 'Choose file'), 'nothing chosen any more');
  assert.ok(hasText(result(), 'div', /^Installed 0\.8\.0 again\. It runs normally\./));
  noToastAfter();
});

test('sending a file: the bar and its words', async () => {
  await bench.open(update);
  await choose(firmware('0.9.0'));
  let progress;
  globalThis.XMLHttpRequest = class {
    constructor() { this.upload = {}; progress = this; }
    open() {}
    setRequestHeader() {}
    send() {}
  };
  press(install(), 'Install');
  await confirm();
  await until(() => progress && progress.upload.onprogress);
  progress.upload.onprogress({ lengthComputable: true, loaded: 40, total: 100 });
  assert.ok(says(install(), 'Sending… 40%'));
  assert.equal(barWidth(install()), width('file', 'send', 0.4));
  progress.upload.onprogress({ lengthComputable: true, loaded: 100, total: 100 });
  assert.ok(says(install(), 'Checking and installing…'));
  assert.equal(barWidth(install()), '70%');
  progress.status = 400;
  progress.responseText = JSON.stringify({ ok: false, error: 'The file is damaged.' });
  progress.onload();
  await bench.toasted('Not installed: The file is damaged.');
  await until(() => title(install()) === 'Install a file');
});

test('a file installed, and the dashboard does not come back', async () => {
  await bench.open(update);
  await choose(firmware('0.9.0'));
  dash.answers['POST /api/update'] = { json: { ok: true, version: '0.9.0' } };
  press(install(), 'Install');
  await confirm();
  await until(() => says(install(), 'Restarting…'));
  dash.offline = true;
  const gaveUp = () => hasText(install(), 'div', /^The dashboard did not come back\./);
  const real = globalThis.setTimeout;
  globalThis.setTimeout = (fn) => real(fn, 0);
  try {
    await until(gaveUp, 'giving up', 15000);
    assert.equal(title(install()), 'Firmware');
    // The page keeps asking; what to do stays there until the dashboard answers.
    const asked = dash.asked('GET /api/update').length;
    await until(() => dash.asked('GET /api/update').length > asked + 2, 'asking again', 15000);
    assert.ok(gaveUp());
    dash.offline = false;
    await until(() => title(install()) === 'Install a file', 'the dashboard is back', 15000);
    assert.ok(!gaveUp());
  } finally {
    globalThis.setTimeout = real;
  }
});

// The Wi-Fi goes when all of the file was sent and before the answer: the dashboard may be restarting into it.
async function sentWithoutAnswer(then) {
  await bench.open(update);
  await choose(firmware('0.9.0'));
  globalThis.XMLHttpRequest = class {
    constructor() { this.upload = {}; }
    open() {}
    setRequestHeader() {}
    send() {
      setTimeout(() => { this.upload.onload(); then(); this.onerror(); }, 0);
    }
  };
  press(install(), 'Install');
  await confirm();
}

test('a file that was sent, without an answer: the page looks what came of it', async () => {
  const from = state.version;
  await sentWithoutAnswer(() => restarted('0.9.0'));
  await until(() => state.version === '0.9.0' && says(install(), /^Restarting|^It runs|new version/i), 'the restart');
  kept(from);
  await until(() => says(install(), 'Done: the dashboard runs 0.9.0.'), 'the new version', 15000);
  assert.ok(!bench.toasts.some(([t]) => t.startsWith('Not installed')), bench.toasts.join(' / '));
});

test('a file that was sent, without an answer, and not installed', async () => {
  const began = Date.now();
  const { uptimeS } = info.device;
  const clock = setInterval(() => { info.device.uptimeS = uptimeS + (Date.now() - began) / 1000 + 1; }, 20);
  try {
    await sentWithoutAnswer(() => {});
    await until(() => hasText(install(), 'div', /^Not installed: the dashboard still runs 0\.8\.0\./), 'what came of it', 15000);
  } finally {
    clearInterval(clock);
  }
});

// ---- back to the previous firmware --------------------------------------------------------------------

test('back to the previous firmware', async () => {
  state.last = { result: 'installed', from: '0.7.0', version: '0.8.0' };
  await bench.open(update);
  assert.ok(!hasText(install(), 'button', /^Go back to/), 'there is none');
  assert.ok(hasText(result(), 'div', /^Updated from 0\.7\.0 to 0\.8\.0\./));
  state.previous = { version: '0.7.0' };
  await until(() => hasText(install(), 'button', 'Go back to 0.7.0'));
  assert.ok(hasText(install(), 'span', 'The previous firmware, 0.7.0, is still on the dashboard.'));

  press(install(), 'Go back to 0.7.0');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  assert.equal(dash.asked('POST /api/update/previous').length, 0);

  dash.answers['POST /api/update/previous'] = { status: 409, json: { error: 'Another update is running.' } };
  press(install(), 'Go back to 0.7.0');
  const question = await confirm();
  assert.ok(question.includes('Go back to firmware 0.7.0?'));
  assert.ok(question.includes('This version is OLDER. It restarts into the firmware from before the last update'));
  await bench.toasted('Not changed: Another update is running.');

  dash.answers['POST /api/update/previous'] = { json: { ok: true, version: '0.7.0', from: '0.8.0', restartInMs: 1500 } };
  await until(() => hasText(install(), 'button', 'Go back to 0.7.0'));
  press(install(), 'Go back to 0.7.0');
  await confirm();
  await until(() => title(install()) === 'Going back to 0.7.0');
  assert.ok(says(install(), 'Restarting…'));
  assert.equal(result().children.length, 0, 'what came of the update before is gone');
  state.last = null;  // as on the dashboard: it restarts into the other firmware
  assert.ok(parseInt(barWidth(install()), 10) < 35, 'nothing to send: the restart starts the bar');
  assert.deepEqual(dash.asked('POST /api/update/previous').at(-1).body, { version: '0.7.0' });
  restarted('0.7.0');
  await until(() => says(install(), /^Trying it out/));
  kept('0.8.0');
  assert.ok(powerNote(install()));
  await until(() => says(install(), 'Done: the dashboard runs 0.7.0.'));
  assert.equal(barWidth(install()), '100%');
  assert.ok(!powerNote(install()), 'nothing to keep in mind any more');
  await until(() => hasText(result(), 'div', /^Went back from 0\.8\.0 to 0\.7\.0\. It runs normally\./));
  noToastAfter();

  // The newer one is the other one now.
  await until(() => hasText(install(), 'button', 'Switch to 0.8.0'));
  assert.ok(hasText(install(), 'span', 'The newer firmware, 0.8.0, is still on the dashboard.'));
  press(install(), 'Switch to 0.8.0');
  const q = await bench.dialog();
  assert.ok(q.textContent.includes('Switch to firmware 0.8.0?'));
  assert.ok(q.textContent.includes('It restarts into this newer firmware, which is still on the dashboard.'));
  assert.ok(!q.textContent.includes('OLDER'));
  press(q, 'Cancel');
});

test('back to the previous firmware, and it went back again', async () => {
  state.previous = { version: '0.7.0' };
  await bench.open(update);
  dash.answers['POST /api/update/previous'] = { json: { ok: true, version: '0.7.0', from: '0.8.0', restartInMs: 1500 } };
  press(install(), 'Go back to 0.7.0');
  await confirm();
  await until(() => says(install(), 'Restarting…'));
  // One look whose answers lie on both sides of the restart: not taken for going back.
  let looks = 0;
  dash.answers['GET /api/update'] = () => ({ json: looks++ === 0 ? { ...state, running: 'app0' } : state });
  restarted('0.7.0');
  await until(() => says(install(), /^Trying it out/));
  assert.ok(looks >= 2);
  assert.ok(!hasText(install(), 'div', /did not start properly/));
  // It crashed in its trial: the bootloader started the firmware from before.
  dash.answers['GET /api/update'] = () => ({ json: state });
  Object.assign(state, { version: '0.8.0', running: 'app0', next: 'app1', pendingVerify: false,
    last: { result: 'rolledBack', version: '0.7.0', from: '0.8.0', message: 'It crashed.' } });
  info.device.uptimeS = 2;
  await until(() => hasText(install(), 'div', /^0\.7\.0 did not start properly, so the dashboard went back to 0\.8\.0\./));
  assert.ok(hasText(install(), 'div', 'It crashed.'));
  await until(() => title(install()) === 'Install a file');
  assert.ok(hasText(result(), 'div', /^The update to 0\.7\.0 did not start properly/));
});

// ---- the rest ------------------------------------------------------------------------------------------

test('what the last update came to', async () => {
  state.last = { result: 'rolledBack', version: '0.9.0', message: 'It crashed.' };
  state.pendingVerify = true;
  state.uploading = true;
  await bench.open(update);
  assert.ok(hasText(result(), 'div', /^The update to 0\.9\.0 did not start properly, so the dashboard went back to the previous firmware\./));
  assert.ok(hasText(result(), 'div', 'It crashed.'));
  assert.ok(hasText(result(), 'div', /^This firmware is new and is being tried out\./));
  assert.ok(hasText(install(), 'p', 'Another update is running right now.'));
  assert.equal(byText(install(), 'button', 'Choose file').disabled, true);
  dash.answers['DELETE /api/update/last'] = { status: 500 };
  state.pendingVerify = false;
  press(result(), 'OK');
  await until(() => !hasText(result(), 'div', /^The update to 0\.9\.0/), 'gone here, also when the dashboard did not answer');
});

test('the device, and restarting it', async () => {
  await bench.open(update);
  const rows = () => device().querySelectorAll('dd').map((d) => d.textContent);
  assert.equal(rows()[0], '0.8.0');
  assert.equal(rows()[5], 'power on');
  device().open = true;
  info.device.reset = 'strange';
  await until(() => rows()[5] === 'strange', 'the page looks again by itself');
  assert.equal(device().open, true);
  info.device.reset = '';
  await until(() => rows()[5] === 'unknown');

  press(device(), 'Restart dashboard');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  press(device(), 'Restart dashboard');
  press(await bench.dialog(), 'Restart');
  await bench.toasted('Restarting…');
  dash.answers['POST /api/restart'] = { status: 503, json: { error: 'An update is running.' } };
  press(device(), 'Restart dashboard');
  press(await bench.dialog(), 'Restart');
  await bench.toasted('An update is running.');
});

test('the report of a crash: to read, to save and to delete', async () => {
  await bench.open(update);
  assert.equal(crash().hidden, true);
  assert.equal(dash.asked('GET /api/crash').length, 0, 'not asked for when there is none');

  // It crashes while the page is open.
  const text = 'MX5 Dash crash report\nTask: display\nReason: <b>unknown</b>\n';
  let version = '0.8.0';
  dash.answers['GET /api/crash'] = () => ({ json: { version, text: `${text}${version}` } });
  Object.assign(info.device, { crashReport: true, uptimeS: 3 });
  await until(() => !crash().hidden, 'the report');
  assert.equal(crash().querySelector('pre').textContent, `${text}0.8.0`);
  const shown = crash().querySelector('pre');
  info.device.uptimeS = 8;
  await wait(1100);
  assert.equal(crash().querySelector('pre'), shown, 'not drawn again: a selected text stays selected');
  assert.equal(dash.asked('GET /api/crash').length, 1);

  const files = [];
  document.addEventListener('click', (e) => { if (e.target.download) files.push(e.target); });
  press(crash(), 'Download');
  assert.equal(files[0].download, 'crash-0.8.0.txt');
  assert.equal(await resolveObjectURL(files[0].href).text(), `${text}0.8.0`);

  version = '0.9.0';
  info.device.uptimeS = 2;
  await until(() => crash().textContent.includes('0.9.0'), 'the newer report, after another crash');

  dash.answers['DELETE /api/crash'] = { status: 500, json: { error: 'No.' } };
  press(crash(), 'Delete');
  press(await bench.dialog(), 'Delete');
  await bench.toasted('Not deleted: No.');
  assert.equal(crash().hidden, false);
  dash.answers['DELETE /api/crash'] = () => { info.device.crashReport = false; return { json: { ok: true } }; };
  press(crash(), 'Delete');
  press(await bench.dialog(), 'Cancel');
  await wait(5);
  assert.equal(crash().hidden, false);
  press(crash(), 'Delete');
  press(await bench.dialog(), 'Delete');
  await until(() => crash().hidden, 'the report to go');
});

test('no answer, and a page in the background', async () => {
  dash.offline = true;
  await bench.open(update);
  assert.equal(title(install()), 'Firmware');
  dash.offline = false;
  await until(() => title(install()) === 'Install a file');
  document.visibilityState = 'hidden';
  await wait(20);
  const asked = dash.requests.length;
  await wait(600);
  assert.equal(dash.requests.length, asked, 'nothing is asked');
});
