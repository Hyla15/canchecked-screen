// Talking to the dashboard about profiles (web/js/profile/device.js) and loading the
// signals the dashboard decodes (web/js/model/signals.js), with fetch and XMLHttpRequest
// replaced by stand-ins that record what the page sends.

import assert from 'node:assert/strict';
import { afterEach, beforeEach, test } from 'node:test';

import { addBuiltinProfile, liveFrames, storeProfile } from '../../web/js/profile/device.js';
import { loadSignals } from '../../web/js/model/signals.js';

let requests;  // every fetch and upload, in order: { method, path, body }
let answers;   // path (without query) or full path -> { status, json } or a function

function answerFor(path) {
  const a = answers[path] ?? answers[path.split('?')[0]];
  if (typeof a === 'function') return a(path);
  return a ?? { status: 404, json: { ok: false, error: 'Not found.' } };
}

class FakeXhr {
  constructor() {
    this.upload = {};
    this.status = 0;
    this.responseText = '';
  }
  open(method, path) {
    this.method = method;
    this.path = path;
  }
  setRequestHeader() {}
  async send(body) {
    const bytes = body instanceof Uint8Array ? body : new Uint8Array(await body.arrayBuffer());
    requests.push({ method: this.method, path: this.path, body: bytes });
    const a = answerFor(this.path);
    if (this.upload.onprogress) this.upload.onprogress({ lengthComputable: true, loaded: bytes.length, total: bytes.length });
    this.status = a.status;
    this.responseText = JSON.stringify(a.json);
    setTimeout(() => this.onload(), 0);
  }
}

beforeEach(() => {
  requests = [];
  answers = {};
  globalThis.fetch = async (path, init = {}) => {
    requests.push({ method: init.method || 'GET', path, body: init.body });
    const a = answerFor(path);
    if (a === 'offline') throw new TypeError('fetch failed');
    return new Response(JSON.stringify(a.json), { status: a.status });
  };
  globalThis.XMLHttpRequest = FakeXhr;
});

afterEach(() => {
  delete globalThis.fetch;
  delete globalThis.XMLHttpRequest;
});

test('liveFrames keeps the IDs seen in the last 5 s', async () => {
  answers['/api/frames'] = {
    status: 200,
    json: {
      frames: [
        { id: 0x300, n: 120, age: 12 },
        { id: 0x301, n: 0, age: 0 },       // counters reset, not seen since
        { id: 0x302, n: 40, age: 5000 },
        { id: 0x303, n: 40, age: 5001 },   // gone quiet
      ],
    },
  };
  assert.deepEqual((await liveFrames()).map((f) => f.id), [0x300, 0x302]);
});

test('liveFrames is empty when the dashboard does not answer', async () => {
  answers['/api/frames'] = 'offline';
  assert.deepEqual(await liveFrames(), []);
  answers['/api/frames'] = { status: 503, json: { ok: false, error: 'busy' } };
  assert.deepEqual(await liveFrames(), []);
});

test('storeProfile sends the DBC first, then the JSON files, then commits all of them', async () => {
  answers['/api/profiles/file'] = { status: 200, json: { ok: true, size: 1 } };
  answers['/api/profiles/commit'] = { status: 200, json: { ok: true, created: true, warnings: [] } };
  const progress = [];
  const dbc = new TextEncoder().encode('VERSION ""\n');
  const result = await storeProfile('emu_black', {
    'profile.json': { schema: 1, id: 'emu_black' },
    'mapping.json': '{"schema":1}\n',
    'source.dbc': dbc,
  }, { activate: true, onProgress: (t) => progress.push(t) });

  assert.deepEqual(requests.map((r) => `${r.method} ${r.path}`), [
    'PUT /api/profiles/file?id=emu_black&name=source.dbc',
    'PUT /api/profiles/file?id=emu_black&name=profile.json',
    'PUT /api/profiles/file?id=emu_black&name=mapping.json',
    'POST /api/profiles/commit',
  ]);
  assert.deepEqual(requests[0].body, dbc);
  assert.deepEqual(JSON.parse(new TextDecoder().decode(requests[1].body)), { schema: 1, id: 'emu_black' });
  assert.equal(new TextDecoder().decode(requests[2].body), '{"schema":1}\n', 'text is sent as it is');
  assert.deepEqual(JSON.parse(requests[3].body), {
    id: 'emu_black', files: ['source.dbc', 'profile.json', 'mapping.json'], activate: true,
  });
  assert.equal(result.created, true);
  assert.equal(progress[0], 'Sending source.dbc (1 of 3)');
  assert.ok(progress.includes('Sending source.dbc (1 of 3): 100%'));
  assert.equal(progress.at(-1), 'The dashboard checks the profile…');
});

test('storeProfile stops at a refused file and does not commit', async () => {
  answers['/api/profiles/file'] = (path) => (path.endsWith('name=signals.json')
    ? { status: 507, json: { ok: false, error: 'Not enough room on the dashboard (12 KB free).' } }
    : { status: 200, json: { ok: true } });
  await assert.rejects(
    storeProfile('me442', { 'signals.json': { schema: 1, messages: [] }, 'profile.json': { schema: 1 } }),
    { message: 'Not enough room on the dashboard (12 KB free).', status: 507 });
  assert.equal(requests.some((r) => r.path === '/api/profiles/commit'), false);
});

test('storeProfile ids and names are encoded in the query', async () => {
  answers['/api/profiles/file'] = { status: 200, json: { ok: true } };
  answers['/api/profiles/commit'] = { status: 200, json: { ok: true } };
  await storeProfile('a&b', { 'mapping.json': {} });
  assert.equal(requests[0].path, '/api/profiles/file?id=a%26b&name=mapping.json');
});

test('loadSignals applies the mapping of the active profile', async () => {
  answers['/api/signals'] = {
    status: 200,
    json: { schema: 1, messages: [{ id: 0x300, ext: false, name: 'ECU1', dlc: 8, signals: [
      { name: 'RPM', start: 0, length: 16, order: 'intel', signed: false, factor: 1, offset: 0, unit: 'rpm' },
    ] }] },
  };
  answers['/api/profiles/file'] = (path) => {
    assert.equal(path, '/api/profiles/file?id=me%20442&name=mapping.json');
    return { status: 200, json: { schema: 1, overrides: [{ msg: 0x300, ext: false, signal: 'RPM', set: { factor: 2 } }] } };
  };
  const layer = await loadSignals({ profile: { id: 'me 442' } });
  const rpm = layer.messages[0].signals.find((s) => s.name === 'RPM');
  assert.equal(rpm.factor, 2);
  assert.equal(rpm.corrected, true);
});

test('loadSignals without signals or mapping gives an empty layer; no answer is an error, not half of it', async () => {
  const mapping = '/api/profiles/file?id=me442&name=mapping.json';
  const gone = { status: 404, json: { ok: false, error: 'Not there.' } };
  answers['/api/signals'] = answers[mapping] = gone;
  const layer = await loadSignals({ profile: { id: 'me442' } });
  assert.deepEqual(layer.messages, []);
  assert.equal(requests.length, 2);
  for (const path of ['/api/signals', mapping]) {
    answers[path] = 'offline';
    await assert.rejects(loadSignals({ profile: { id: 'me442' } }), /not reachable/i, path);
    answers[path] = gone;
  }

  requests = [];
  answers['/api/signals'] = { status: 200, json: { schema: 1, messages: [] } };
  await loadSignals(null);
  assert.deepEqual(requests.map((r) => r.path), ['/api/signals'], 'no profile id: no mapping asked for');
});

test('addBuiltinProfile asks the dashboard to put a built-in profile back', async () => {
  answers['/api/profiles/builtin'] = { status: 200, json: { ok: true, created: true, warnings: [] } };
  const res = await addBuiltinProfile('haltech');
  assert.equal(res.created, true);
  assert.equal(requests.length, 1);
  assert.equal(requests[0].method, 'POST');
  assert.equal(requests[0].path, '/api/profiles/builtin');
  assert.deepEqual(JSON.parse(requests[0].body), { id: 'haltech' });
  answers['/api/profiles/builtin'] = { status: 409, json: { ok: false, error: "A profile 'haltech' is in the list already." } };
  await assert.rejects(addBuiltinProfile('haltech'), /in the list already/);
});
