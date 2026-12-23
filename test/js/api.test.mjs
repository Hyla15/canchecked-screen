// Talking to the dashboard (web/js/api.js): requests, uploads, errors and polling.

import assert from 'node:assert/strict';
import { afterEach, mock, test } from 'node:test';

import { startDashboard } from './mock_dashboard.mjs';
import { ApiError, answersAreIn, api, download, repeat, requestInit, upload } from '../../web/js/api.js';

let dash = null;
afterEach(() => {
  if (dash) dash.stop();
  dash = null;
});

const NOT_REACHABLE = { name: 'Error', message: 'The dashboard is not reachable. Check the Wi-Fi connection.', status: 0 };

test('api gives the answer, or an error with the words and status of the dashboard', async () => {
  dash = await startDashboard({ server: false });
  dash.answers['GET /api/device'] = { json: { brightness: 200 } };
  assert.deepEqual(await api('GET', '/api/device'), { brightness: 200 });

  dash.answers['PUT /api/wifi'] = { status: 400, json: { ok: false, error: 'The password is too short.' } };
  await assert.rejects(api('PUT', '/api/wifi', { a: 1 }), (e) => e instanceof ApiError && e.status === 400 && e.message === 'The password is too short.');
  assert.deepEqual(dash.requests.at(-1), { method: 'PUT', path: '/api/wifi', body: { a: 1 } });

  dash.answers['GET /api/device'] = { status: 503, bytes: '<html>' };
  await assert.rejects(api('GET', '/api/device'), { message: 'The dashboard answered 503.', status: 503 });
  dash.answers['GET /api/device'] = { bytes: '' };
  assert.equal(await api('GET', '/api/device'), null, 'an answer without JSON');

  dash.offline = true;
  await assert.rejects(api('GET', '/api/device'), NOT_REACHABLE);
});

test('a tab waits for its first answers, and for what those lead to, but not for ever', async () => {
  const waiting = [];
  globalThis.fetch = () => new Promise((resolve) => { waiting.push(() => resolve(new Response('{}'))); });
  const turn = () => new Promise((resolve) => { setTimeout(resolve, 5); });
  try {
    let there = false;
    await answersAreIn(1000);  // nothing is asked
    const first = api('GET', '/api/screen').then(() => api('GET', '/api/layouts'));
    answersAreIn(1000).then(() => { there = true; });
    await turn();
    assert.equal(there, false);
    waiting.shift()();
    await turn();
    assert.equal(there, false, 'the second request came after the first');
    waiting.shift()();
    await first;
    await turn();
    assert.equal(there, true);

    const slow = api('GET', '/api/update');
    const from = performance.now();
    await answersAreIn(30);
    assert.ok(performance.now() - from >= 25);
    waiting.shift()();
    await slow;
  } finally {
    delete globalThis.fetch;
  }
});

test('api gives up after its time', async () => {
  globalThis.fetch = (path, { signal }) => new Promise((resolve, reject) => {
    signal.addEventListener('abort', () => reject(new Error('aborted')));
  });
  try {
    await assert.rejects(api('GET', '/api/slow', undefined, { timeout: 5 }), NOT_REACHABLE);
    await assert.rejects(download('/api/slow', { timeout: 5 }), NOT_REACHABLE);
  } finally {
    delete globalThis.fetch;
  }
});

test('an answer that stalls halfway is given up too', async () => {
  globalThis.fetch = async (path, { signal }) => new Response(new ReadableStream({
    start(c) {
      c.enqueue(new TextEncoder().encode('{"a":'));
      signal.addEventListener('abort', () => c.error(new Error('aborted')));
    },
  }));
  try {
    await assert.rejects(api('GET', '/api/slow', undefined, { timeout: 5 }), NOT_REACHABLE);
    await assert.rejects(download('/api/slow', { timeout: 5 }), NOT_REACHABLE);
    await assert.rejects(download('/api/slow', { as: 'text', timeout: 5 }), NOT_REACHABLE);
  } finally {
    delete globalThis.fetch;
  }
});

test('download gives bytes or text, with the same errors as api', async () => {
  dash = await startDashboard({ server: false });
  dash.answers['GET /api/profiles/file'] = { bytes: 'VERSION' };
  assert.deepEqual(await download('/api/profiles/file?id=a'), new TextEncoder().encode('VERSION'));
  assert.equal(await download('/api/profiles/file?id=a', { as: 'text' }), 'VERSION');
  await assert.rejects(download('/api/startup/custom'), { message: 'Not found.', status: 404 });
  dash.answers['GET /api/startup/custom'] = { status: 500, bytes: 'oops' };
  await assert.rejects(download('/api/startup/custom'), { message: 'The dashboard answered 500.', status: 500 });
  dash.offline = true;
  await assert.rejects(download('/api/startup/custom'), NOT_REACHABLE);
});

test('upload follows the progress and gives the answer', async () => {
  dash = await startDashboard({ server: false });
  dash.answers['POST /api/update'] = { json: { ok: true, version: '1.2.3' } };
  const progress = [];
  const file = new Uint8Array(1000).fill(7);
  assert.deepEqual(await upload('/api/update', file, (p) => progress.push(p)), { ok: true, version: '1.2.3' });
  assert.deepEqual(progress, [0.5, 1]);
  assert.deepEqual(dash.requests[0].body, file);
  assert.deepEqual(await upload('/api/update', file), { ok: true, version: '1.2.3' }, 'without a listener');

  dash.answers['PUT /api/background/a'] = { status: 507, json: { ok: false, error: 'Not enough room.' } };
  await assert.rejects(upload('/api/background/a', file, null, { method: 'PUT' }), { message: 'Not enough room.', status: 507 });
  dash.answers['PUT /api/background/a'] = { status: 500, bytes: 'oops' };
  await assert.rejects(upload('/api/background/a', file, null, { method: 'PUT' }), { message: 'The dashboard answered 500.', status: 500 });
  dash.offline = true;
  await assert.rejects(upload('/api/update', file), {
    message: 'The connection broke off during the upload. Nothing was changed; try again.', status: 0,
  });
});

test('an upload says what it is, and gives up after ten minutes', async () => {
  let xhr;
  globalThis.XMLHttpRequest = class {
    upload = {};
    headers = {};
    constructor() { xhr = this; }
    open() {}
    setRequestHeader(name, value) { this.headers[name] = value; }
    send() { setTimeout(() => this.ontimeout(), 0); }
  };
  try {
    await assert.rejects(upload('/api/update', new Uint8Array(1)), { message: 'The upload took too long. Nothing was changed; try again.', status: 0 });
    assert.equal(xhr.headers['Content-Type'], 'application/octet-stream');
    assert.equal(xhr.timeout, 600000);
    xhr.upload.onprogress({ lengthComputable: false });
  } finally {
    delete globalThis.XMLHttpRequest;
  }
});

test('an upload that is sent waits for an answer for a while, not for ten minutes', async () => {
  let xhr;
  globalThis.XMLHttpRequest = class {
    upload = {};
    constructor() { xhr = this; }
    open() {}
    setRequestHeader() {}
    abort() { this.aborted = true; }
    send() { setTimeout(() => this.upload.onload(), 0); }  // all sent, and then nothing
  };
  try {
    await assert.rejects(upload('/api/background/1', new Uint8Array(1), null, { method: 'PUT', answerMs: 5 }), {
      message: 'The dashboard got the file but did not answer; it may have restarted. Look whether the change is there, and try again if it is not.',
      status: 0,
    });
    assert.ok(xhr.aborted);

    // An answer in time: no waiting left behind.
    globalThis.XMLHttpRequest = class {
      upload = {};
      constructor() { xhr = this; }
      open() {}
      setRequestHeader() {}
      abort() { this.aborted = true; }
      send() {
        this.upload.onload();
        this.status = 200;
        this.responseText = '{"ok":true}';
        setTimeout(() => this.onload(), 0);
      }
    };
    assert.deepEqual(await upload('/api/update', new Uint8Array(1), null, { answerMs: 20 }), { ok: true });
    await new Promise((r) => { setTimeout(r, 40); });
    assert.ok(!xhr.aborted);
  } finally {
    delete globalThis.XMLHttpRequest;
  }
});

// The dashboard refuses a change without application/json or application/octet-stream
// (dashcore/request_guard): every change the page sends must carry one.
test('changes carry application/json, also without a body', () => {
  for (const method of ['POST', 'PUT', 'DELETE']) {
    assert.equal(requestInit(method).headers['Content-Type'], 'application/json', method);
  }
  const init = requestInit('POST', { on: true });
  assert.equal(init.body, '{"on":true}');
  assert.equal(requestInit('PUT', '{"a":1}').body, '{"a":1}');
});

test('reads send no content type and no body', () => {
  const init = requestInit('GET');
  assert.equal(init.headers['Content-Type'], undefined);
  assert.equal(init.body, undefined);
  assert.equal(init.cache, 'no-store');
});

// On a weak Wi-Fi an answer can take seconds: polling must wait for it, not stack requests.
test('repeat waits for the previous call before it schedules the next', async () => {
  mock.timers.enable({ apis: ['setTimeout'] });
  try {
    const calls = [];
    let finish = null;
    const stop = repeat(() => {
      calls.push('call');
      return new Promise((r) => { finish = r; });
    }, 1000);
    mock.timers.tick(999);
    assert.equal(calls.length, 0);
    mock.timers.tick(1);
    assert.equal(calls.length, 1);
    mock.timers.tick(5000);  // the answer is still on its way
    assert.equal(calls.length, 1);
    finish();
    await Promise.resolve();
    await Promise.resolve();
    mock.timers.tick(999);
    assert.equal(calls.length, 1);
    mock.timers.tick(1);
    assert.equal(calls.length, 2);
    stop();
    finish();
    await Promise.resolve();
    await Promise.resolve();
    mock.timers.tick(10000);
    assert.equal(calls.length, 2);
  } finally {
    mock.timers.reset();
  }
});

test('repeat keeps going after a failed call and stops from inside', async () => {
  mock.timers.enable({ apis: ['setTimeout'] });
  try {
    let n = 0;
    let stop = null;
    stop = repeat(async () => {
      n += 1;
      if (n === 1) throw new Error('no answer');
      if (n === 3) stop();
    }, 100, { now: true });
    for (let i = 0; i < 10; i++) {
      await Promise.resolve();
      await Promise.resolve();
      await Promise.resolve();
      mock.timers.tick(100);
    }
    assert.equal(n, 3);
  } finally {
    mock.timers.reset();
  }
});
