// The codes of the requests on another network than the dashboard's own Wi-Fi: who listens in can do
// nothing with what comes by, and the page keeps working through restarts, lost answers and tabs. The
// rules are those of the mock server (tools/mock_access.mjs), which does as the firmware
// (test/test_page_session); the page is web/js/api.js as it is, every import with a name of its own as a
// tab of its own.

import assert from 'node:assert/strict';
import { connect } from 'node:net';
import { after, afterEach, before, beforeEach, test } from 'node:test';

import * as session from '../../web/js/model/page_session.js';
import { Device, challengeOf, logIn, options } from './coded_device.mjs';
import { startDashboard } from './mock_dashboard.mjs';

const PASSWORD = 'garage door';

class Storage {
  items = new Map();
  getItem(k) { return this.items.has(k) ? this.items.get(k) : null; }
  setItem(k, v) { this.items.set(k, String(v)); }
  removeItem(k) { this.items.delete(k); }
}

let dash;
let base;
let secret;  // of a device that has logged in
let tabs = 0;

// Requests past the page, without a code.
const plain = (method, path, body) => dash.real(base + path, options(method, body));
const post = (path, body) => plain('POST', path, body);
const elsewhere = (on) => post('/__elsewhere', { on });
const restarted = () => post('/__restarted');
// Something that another phone does on the own Wi-Fi.
async function atHome(method, path, body) {
  await elsewhere(false);
  const res = await plain(method, path, body);
  await elsewhere(true);
  assert.equal(res.status, 200, await res.text());
}

before(async () => {
  dash = await startDashboard({ options: ['--elsewhere'] });
  base = dash.base;
});
after(() => {
  delete globalThis.localStorage;
  dash.stop();
});
beforeEach(async () => {
  await atHome('PUT', '/api/wifi', { page: { open: true, password: PASSWORD } });
  await restarted();  // also ends a pause after wrong passwords
  secret = (await logIn(base, PASSWORD)).secret;
  assert.match(secret, /^[0-9a-f]{64}$/);
});
afterEach(() => { dash.answers = {}; });

// A tab of a browser with this storage.
async function openTab(storage) {
  Object.defineProperty(globalThis, 'localStorage', { value: storage, configurable: true, writable: true });
  dash.requests.length = 0;
  return import(`../../web/js/api.js?tab=${++tabs}`);
}
function loggedIn() {
  const storage = new Storage();
  storage.setItem('dash.device', secret);
  return storage;
}
const brightness = async (device) => (await (await device.ask('GET', '/api/device')).json()).brightness;
const picture = async (device) => new Uint8Array(await (await device.ask('GET', '/api/startup/raccoon')).arrayBuffer());

// ---- What somebody who listens in could try ----------------------------------------------------

test('a request that was overheard does nothing when it is sent again', async () => {
  const device = await Device.start(base, secret);
  const overheard = device.make('PUT', '/api/device', { brightness: 100 });
  assert.equal((await device.send(overheard)).status, 200);
  assert.equal((await device.ask('PUT', '/api/device', { brightness: 50 })).status, 200);
  for (let i = 0; i < 3; i++) {
    const again = await device.send(overheard);
    assert.equal(again.status, 409);
    const { lock, first } = await again.json();
    assert.equal(lock, 'repeat');
    assert.equal(first.status, 200, 'what came of the first one');
    assert.equal(first.answer.brightness, 100);
  }
  assert.equal(await brightness(device), 50);

  // Reading neither.
  const read = device.make('GET', '/api/wifi');
  assert.equal((await device.send(read)).status, 200);
  const again = await device.send(read);
  assert.equal(again.status, 409);
  assert.deepEqual(Object.keys(await again.json()).sort(), ['error', 'lock', 'ok']);
});

test('a request that was changed on its way does nothing', async () => {
  const device = await Device.start(base, secret);
  const was = await brightness(device);
  const make = () => device.make('PUT', '/api/device', { brightness: 77 });
  const changed = ({ path, init }, { path: other = path, headers, ...rest }) => ({
    path: other, init: { ...init, ...rest, headers: { ...init.headers, ...headers } },
  });
  const refused = async (request, status, lock) => {
    const res = await device.send(request);
    assert.equal(res.status, status, `${request.init.method} ${request.path}`);
    assert.equal((await res.json()).lock, lock, request.path);
  };
  // The path, the query, the method and the content type.
  await refused(changed(make(), { path: '/api/screen' }), 401, 'session');
  await refused(changed(make(), { path: '/api/device?x=1' }), 401, 'session');
  await refused(changed(device.make('PUT', '/api/startup/custom'), { method: 'DELETE' }), 401, 'session');
  await refused(changed(make(), { headers: { 'Content-Type': 'application/octet-stream' } }), 401, 'session');
  const file = device.make('GET', '/api/profiles/file?id=mx5_me442&name=mapping.json');
  await refused(changed(file, { path: '/api/profiles/file?id=mx5_me442&name=signals.json' }), 401, 'session');
  // The number, and the hash of the content.
  for (const [place, value] of [[1, '999'], [2, 'a'.repeat(64)]]) {
    const request = make();
    const parts = request.init.headers['X-Dash-Code'].split('.');
    parts[place] = value;
    await refused(changed(request, { headers: { 'X-Dash-Code': parts.join('.') } }), 401, 'session');
  }
  // The content only: found when it is all there, before anything is done with it.
  const request = make();
  await refused(changed(request, { body: '{"brightness":200}' }), 400, undefined);
  await refused(changed(make(), { body: undefined }), 400, undefined);
  assert.equal(await brightness(device), was);
  // Nothing was done with that one, so the page may send it again: with a code of its own.
  await refused(request, 401, 'session');
  assert.equal((await device.send(make())).status, 200);
  assert.equal(await brightness(device), 77);
});

test('an upload that was changed on its way is not kept', async () => {
  const device = await Device.start(base, secret);
  const swap = ({ path, init }, body) => ({ path, init: { ...init, body } });
  const file = new Uint8Array(300000).fill(65);
  const bad = file.slice();
  bad[299999] = 66;
  const upload = device.make('PUT', '/api/profiles/file?id=changed&name=source.dbc', file);
  assert.equal((await device.send(swap(upload, bad))).status, 400);
  const commit = await device.ask('POST', '/api/profiles/commit', { id: 'changed', files: ['source.dbc'] });
  assert.match((await commit.json()).error, /^source\.dbc was not uploaded/);

  const good = await picture(device);
  const other = good.slice();
  other[other.length - 1] ^= 1;
  for (const place of ['/api/startup/custom', '/api/background/1']) {
    assert.equal((await device.send(swap(device.make('PUT', place, good), other))).status, 400, place);
    assert.equal((await device.ask('GET', place)).status, 404, place);
  }
});

test('content that nothing would look at is refused', async () => {
  const device = await Device.start(base, secret);
  for (const [method, path] of [['POST', '/api/frames/reset'], ['DELETE', '/api/startup/custom'], ['POST', '/api/wifi/scan']]) {
    assert.equal((await device.ask(method, path, { a: 1 })).status, 400, path);
    const { init } = device.make(method, path);
    assert.equal((await device.send({ path, init: { ...init, body: '{}' } })).status, 400, path);
    assert.equal((await device.ask(method, path)).status, 200, path);
  }
});

test('what comes by when logging in and starting a session is of no use', async () => {
  const seen = await logIn(base, PASSWORD);
  const { devices } = seen.answer;
  assert.deepEqual(seen.answer, { ok: true, devices });
  const challenge = await challengeOf(base);
  for (const proof of [seen.sent.proof, devices, '0'.repeat(64), '', undefined]) {
    const res = await post('/api/session', { challenge, proof });
    assert.equal(res.status, 401);
    assert.equal((await res.json()).lock, 'login');
  }
  // The proof of a session that was started does not start another.
  const mine = { challenge, proof: session.sessionProof(secret, challenge) };
  const { session: id } = await (await post('/api/session', mine)).json();
  assert.match(id, /^[0-9a-f]{16}$/);
  const again = await post('/api/session', mine);
  assert.equal(again.status, 401);
  const answer = await again.json();
  assert.deepEqual([answer.lock, answer.session], ['session', undefined]);
  // And the id of a session is not enough for a code.
  const device = await Device.start(base, secret);
  const stolen = device.make('GET', '/api/wifi');
  stolen.init.headers['X-Dash-Code'] = stolen.init.headers['X-Dash-Code'].replace(/^[0-9a-f]+/, id);
  assert.equal((await device.send(stolen)).status, 401);
});

test('the live key opens the live values and nothing else', async () => {
  const device = await Device.start(base, secret);
  const { live } = await (await device.ask('GET', '/api/info')).json();
  assert.match(live, /^[0-9a-f]{32}$/);
  for (const name of ['X-Dash-Key', 'X-Dash-Code', 'Authorization']) {
    for (const path of ['/api/info', '/api/wifi']) {
      assert.equal((await dash.real(base + path, { headers: { [name]: live } })).status, 401, `${name} ${path}`);
    }
  }
  const challenge = await challengeOf(base);
  assert.equal((await post('/api/session', { challenge, proof: live })).status, 401);
  assert.equal((await post('/api/login', { challenge, proof: live })).status, 403);
});

test('wrong codes and proofs keep nobody out', async () => {
  const device = await Device.start(base, secret);
  const wrong = `${device.make('GET', '/api/info').init.headers['X-Dash-Code'].slice(0, -4)}0000`;
  for (let i = 0; i < 30; i++) {
    assert.equal((await dash.real(`${base}/api/info`, { headers: { 'X-Dash-Code': wrong } })).status, 401);
    assert.equal((await post('/api/session', { challenge: await challengeOf(base), proof: 'a'.repeat(64) })).status, 401);
    assert.equal((await post('/api/login/challenge')).status, 200);
  }
  assert.equal((await device.ask('GET', '/api/info')).status, 200, 'the session is still there');
  assert.equal((await logIn(base, PASSWORD)).status, 200, 'no pause');
  // Wrong passwords do pause logging in, but not who has logged in already.
  for (let i = 0; i < 5; i++) assert.equal((await logIn(base, 'guess')).status, 403);
  assert.equal((await logIn(base, PASSWORD)).status, 429);
  assert.equal((await device.ask('GET', '/api/info')).status, 200);
  assert.equal((await (await Device.start(base, secret)).ask('GET', '/api/info')).status, 200, 'also in a new tab');
});

test('no secret, hash or session key in anything the page sends or gets', async () => {
  const seen = [];
  const { api, setSecret, upload } = await openTab(new Storage());
  const before = globalThis.fetch;
  const keys = new Set();
  const { code } = session.PageSession.prototype;
  session.PageSession.prototype.code = function codeAndKeepTheKey(line) {
    keys.add(this.key);
    return code.call(this, line);
  };
  globalThis.fetch = async (path, init) => {
    const res = await before(path, init);
    seen.push(path, JSON.stringify(init.headers), String(init.body), await res.clone().text());
    return res;
  };
  let hash;
  let devices;
  let mine;
  try {
    // As pages/login.js does it.
    const { challenge, salt, rounds } = await api('POST', '/api/login/challenge');
    hash = session.passwordHash(PASSWORD, { salt, rounds });
    ({ devices } = await api('POST', '/api/login', { challenge, proof: session.loginProof(hash, challenge) }));
    mine = session.deviceSecret(hash, devices);
    setSecret(mine);
    await Promise.all(['info', 'wifi', 'screen', 'catalog', 'device', 'update', 'time'].map((name) => api('GET', `/api/${name}`)));
    await upload('/api/profiles/file?id=big&name=source.dbc', new Uint8Array(10), null, { method: 'PUT' });
  } finally {
    session.PageSession.prototype.code = code;
    globalThis.fetch = before;
  }
  assert.equal(keys.size, 1);
  assert.ok(seen.length > 40);
  const all = seen.join('\n');
  assert.ok(all.includes(devices), 'this one is no secret');
  for (const [what, value] of [['the password', PASSWORD], ['its hash', hash], ['the secret', mine], ["the session's key", [...keys][0]]]) {
    assert.ok(!all.includes(value), what);
  }
});

// ---- The page keeps working --------------------------------------------------------------------

test('requests that overtake each other all count', async () => {
  const device = await Device.start(base, secret);
  const requests = Array.from({ length: 60 }, () => device.make('GET', '/api/time'));
  const answers = await Promise.all(requests.map((_, i) => device.send(requests[(i * 37) % 60])));
  assert.ok(answers.every((r) => r.status === 200));
  const tooLate = device.make('GET', '/api/time');
  const late = device.make('GET', '/api/time');
  for (let i = 0; i < 254; i++) device.make('GET', '/api/time');
  assert.equal((await device.ask('GET', '/api/time')).status, 200);
  assert.equal((await device.send(late)).status, 200, '255 numbers later');
  assert.equal((await device.send(tooLate)).status, 409, 'too old to know whether it was here');
});

test('the page starts one session for all that it asks at once, and then asks nothing extra', async () => {
  const { api } = await openTab(loggedIn());
  const [info, device] = await Promise.all([api('GET', '/api/info'), api('GET', '/api/device'), api('GET', '/api/time'), api('GET', '/api/wifi')]);
  assert.ok(info.firmware && device.width);
  assert.equal(dash.asked('POST /api/session').length, 1);
  assert.equal(dash.requests.length, 4 + 1 + 4);
  dash.requests.length = 0;
  await api('GET', '/api/info');
  assert.deepEqual(dash.requests.map((r) => r.path), ['/api/info']);
});

test('two tabs and two devices, each with a session of its own', async () => {
  const storage = loggedIn();
  const one = await openTab(storage);
  const two = await openTab(storage);
  const other = await Device.start(base, (await logIn(base, PASSWORD)).secret);
  for (let i = 0; i < 5; i++) {
    const [a, b, c] = await Promise.all([
      one.api('PUT', '/api/device', { brightness: 100 + i }), two.api('GET', '/api/time'), other.ask('GET', '/api/wifi'),
    ]);
    assert.equal(a.brightness, 100 + i);
    assert.equal(b.rtc, true);
    assert.equal(c.status, 200);
  }
  assert.equal(dash.asked('POST /api/session').length, 2);
  const ids = dash.requests.map((r) => (r.headers['X-Dash-Code'] || '').split('.')[0]).filter(Boolean);
  assert.equal(new Set(ids).size, 2);
});

test('after a restart the page goes on without asking for the password', async () => {
  const { api, onLocked } = await openTab(loggedIn());
  const locks = [];
  onLocked((why) => locks.push(why));
  const at = async () => (await api('GET', '/api/screen')).config.activePage;
  const page = await at();
  for (let round = 1; round <= 3; round++) {
    await restarted();
    dash.requests.length = 0;
    // Each of these is refused once and then done once: a page of two would be back where it was.
    await Promise.all([api('POST', '/api/nav', { action: 'right' }), api('GET', '/api/info'), api('GET', '/api/wifi')]);
    assert.equal(dash.asked('POST /api/session').length, 1);
    assert.equal(await at(), (page + round) % 2);
  }
  assert.deepEqual(locks, []);
});

test('a new password and "Log out every device" end what every device remembers', async () => {
  for (const [change, password] of [
    [() => atHome('POST', '/api/wifi/logout'), PASSWORD],
    [() => atHome('PUT', '/api/wifi', { page: { password: 'another door' } }), 'another door'],
    [() => atHome('PUT', '/api/wifi', { page: { password: 'another door' } }), 'another door'],  // the same one, set again
  ]) {
    const storage = loggedIn();
    const { api, onLocked, setSecret } = await openTab(storage);
    const locks = [];
    onLocked((why) => locks.push(why));
    await api('PUT', '/api/device', { brightness: 60 });
    await change();
    await assert.rejects(api('PUT', '/api/device', { brightness: 13 }), { status: 401, lock: 'login' });
    assert.deepEqual(locks, ['login']);
    assert.equal(storage.getItem('dash.device'), null);
    await assert.rejects(Device.start(base, secret), /401 Log in again\./);
    // Logging in again is all there is to it.
    const { secret: fresh } = await logIn(base, password);
    assert.notEqual(fresh, secret);
    secret = fresh;
    setSecret(secret);
    assert.equal((await api('GET', '/api/device')).brightness, 60);
  }
});

test('another tab that logged in helps this one', async () => {
  const storage = loggedIn();
  const { api } = await openTab(storage);
  await api('GET', '/api/info');
  await atHome('POST', '/api/wifi/logout');
  const fresh = await logIn(base, PASSWORD);
  // The other tab stores the new secret while this one is answering with the old.
  dash.answers['POST /api/session'] = async (request) => {
    delete dash.answers['POST /api/session'];
    storage.setItem('dash.device', fresh.secret);
    const res = await post(request.path, request.body);
    return { status: res.status, json: await res.json() };
  };
  assert.ok((await api('GET', '/api/info')).firmware);
  assert.equal(storage.getItem('dash.device'), fresh.secret);
});

test('with the storage of the browser blocked the page works until it is closed', async () => {
  const no = () => { throw new Error('blocked'); };
  const { api, setSecret } = await openTab({ getItem: no, setItem: no, removeItem: no });
  await assert.rejects(api('GET', '/api/info'), { lock: 'login' });
  setSecret(secret);
  assert.ok((await api('GET', '/api/info')).firmware);
  await restarted();
  assert.ok((await api('GET', '/api/info')).firmware);
});

test('a session that cannot be started says so, and is tried a few times only', async () => {
  const storage = loggedIn();
  const { api } = await openTab(storage);
  const refusal = async (error) => ({ status: 401, json: { ok: false, error, lock: 'session', challenge: await challengeOf(base) } });
  dash.answers['POST /api/session'] = await refusal('Too late.');
  await assert.rejects(api('GET', '/api/info'), { message: 'Too late.', status: 401, lock: 'session' });
  assert.equal(dash.asked('POST /api/session').length, 3);
  assert.equal(storage.getItem('dash.device'), secret, 'the secret is kept');
  dash.answers = {};
  assert.ok((await api('GET', '/api/info')).firmware);
  // And a dashboard that keeps refusing the request itself does not keep the page busy.
  dash.requests.length = 0;
  dash.answers['GET /api/time'] = await refusal('No.');
  await assert.rejects(api('GET', '/api/time'), { message: 'No.', lock: 'session' });
  assert.equal(dash.asked('GET /api/time').length, 2);
});

test('paths and content with other characters', async () => {
  const { api, download } = await openTab(loggedIn());
  await assert.rejects(api('GET', '/api/profiles/file?id=my car&name=é.json'), { status: 400 });
  await assert.rejects(download('/api/profiles/file?id=%7Bx%7D&name="a"'), { status: 400 });
  await assert.rejects(api('DELETE', '/api/profiles?id=café 🚗'), { status: 400, message: "There is no profile 'café 🚗'." });
  assert.equal(dash.requests.at(-1).path, '/api/profiles?id=caf%C3%A9%20%F0%9F%9A%97');
  const res = await api('POST', '/api/time', { now: Date.now(), tz: 'CET-1CEST,M3.5.0,M10.5.0/3', zone: 'Café 🚗' });
  assert.equal(res.zone, 'Café 🚗');
});

// ---- Uploads -----------------------------------------------------------------------------------

const FILE = '/api/profiles/file?id=big&name=source.dbc';
const bigFile = () => new Uint8Array(4 * 1024 * 1024 - 5).map((_, i) => (i * 31) >> 3);
const put = (upload, path, file, onProgress = null) => upload(path, file, onProgress, { method: 'PUT' });

test('a large upload, also after a restart: it is sent once', async () => {
  const { upload } = await openTab(loggedIn());
  const file = bigFile();
  const progress = [];
  assert.deepEqual(await put(upload, FILE, new Blob([file]), (p) => progress.push(p)), { ok: true, size: file.length });
  assert.equal(progress.at(-1), 1);
  await restarted();
  dash.requests.length = 0;
  assert.deepEqual(await put(upload, FILE, file), { ok: true, size: file.length });
  assert.equal(dash.asked('PUT /api/profiles/file').length, 1, 'something small found out first that the session was gone');
});

test('a restart just before the upload: the page sends it once more', async () => {
  const { upload } = await openTab(loggedIn());
  dash.answers['GET /api/device'] = async () => {
    await restarted();
    return { json: {} };
  };
  const file = bigFile();
  assert.deepEqual(await put(upload, FILE, file), { ok: true, size: file.length });
  assert.equal(dash.asked('PUT /api/profiles/file').length, 2);
});

test('the browser sends an upload twice by itself, as the first answer got lost', async () => {
  const { upload } = await openTab(loggedIn());
  // As Chrome does with a PUT on a dead connection: the page only sees what comes of the second.
  const firsts = [];
  const twice = async ({ path, body, headers }) => {
    const init = { method: 'PUT', body, headers };
    firsts.push((await dash.real(base + path, init)).status);
    const second = await dash.real(base + path, init);
    assert.equal(second.status, 409);
    return { status: second.status, json: await second.json() };
  };
  dash.answers['PUT /api/background/1'] = twice;
  dash.answers['PUT /api/profiles/file'] = twice;
  const file = await picture(await Device.start(base, secret));
  const answer = await put(upload, '/api/background/1', file);
  assert.equal(answer.ok, true);
  assert.equal(answer.size, file.length);
  // The same when the first one was refused: the page says why.
  await assert.rejects(put(upload, '/api/profiles/file?id=big&name=other.txt', file), {
    status: 400, message: 'A profile has profile.json, signals.json, mapping.json and source.dbc.',
  });
  assert.deepEqual(firsts, [200, 400]);
});

test('the browser sends an upload again of which the first broke off', async () => {
  const { upload } = await openTab(loggedIn());
  const file = new Uint8Array(200000).fill(9);
  let times = 0;
  dash.answers['PUT /api/profiles/file'] = async ({ path, body, headers }) => {
    if (times++) return null;  // from the page, with a code of its own: to the dashboard itself
    const { port, hostname, host } = new URL(base);
    // Half of it, and then the connection is gone.
    await new Promise((resolve) => {
      const socket = connect(Number(port), hostname, () => {
        const lines = Object.entries({ Host: host, 'Content-Length': file.length, ...headers }).map(([k, v]) => `${k}: ${v}\r\n`);
        socket.write(`PUT ${path} HTTP/1.1\r\n${lines.join('')}\r\n`);
        socket.write(file.subarray(0, 100000), () => setTimeout(() => socket.destroy(), 50));
      });
      socket.on('error', () => {});
      socket.on('close', () => setTimeout(resolve, 50));
    });
    const res = await dash.real(base + path, { method: 'PUT', body, headers });
    assert.equal(res.status, 401, 'nothing was done with it, so it is not a repeat');
    return { status: res.status, json: await res.json() };
  };
  assert.deepEqual(await put(upload, FILE, file), { ok: true, size: file.length });
  assert.equal(times, 2);
});

test('a repeat of which nothing is known any more: reading goes again, a change says to look', async () => {
  const { api } = await openTab(loggedIn());
  await api('GET', '/api/info');
  const repeat = { status: 409, json: { ok: false, error: 'It was here before.', lock: 'repeat' } };
  dash.answers['PUT /api/device'] = repeat;
  await assert.rejects(api('PUT', '/api/device', { brightness: 5 }), { message: 'It was here before.', status: 409 });
  assert.equal(dash.asked('PUT /api/device').length, 1);
  dash.answers['GET /api/time'] = () => {
    delete dash.answers['GET /api/time'];
    return repeat;
  };
  assert.equal((await api('GET', '/api/time')).rtc, true);
  assert.equal(dash.asked('GET /api/time').length, 2);
});

// ---- The dashboard's own Wi-Fi, and the page of before -----------------------------------------

test('on the own Wi-Fi there are no sessions and no codes', async () => {
  await elsewhere(false);
  try {
    for (const storage of [new Storage(), loggedIn()]) {
      const { api, download, upload } = await openTab(storage);
      await api('GET', '/api/info');
      await api('PUT', '/api/device', { brightness: 90 });
      await download('/api/startup/raccoon');
      await put(upload, FILE, new Uint8Array(1000));
      assert.equal(dash.asked('POST /api/session').length, 0);
      assert.ok(dash.requests.length >= 4 && dash.requests.every((r) => !('X-Dash-Code' in r.headers)));
    }
    assert.deepEqual(await (await post('/api/session', {})).json(), { ok: true });
  } finally {
    await elsewhere(true);
  }
});

test('the key of an older page is removed and never sent', async () => {
  const storage = new Storage();
  storage.setItem('dash.key', 'an old key');
  const { api } = await openTab(storage);
  assert.equal(storage.getItem('dash.key'), null);
  await assert.rejects(api('GET', '/api/info'), { lock: 'login' });
  assert.deepEqual(dash.requests.map((r) => [r.path, r.headers]), [['/api/info', {}]]);
});
