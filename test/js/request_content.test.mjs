// The code of a request says what its content must be (docs/web-api.md, Security), and the firmware
// compares the two while a handler reads it. So a handler that reads it has to say so
// (web::routeWithContent), and may not get at it in another way.

import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { root } from '../../tools/cli.mjs';
import { WITH_CONTENT } from '../../tools/mock_access.mjs';
import { startDashboard } from './mock_dashboard.mjs';

const read = (path) => readFileSync(join(root, path), 'utf8').replace(/\r/g, '');
const FILES = [...readdirSync(join(root, 'src/web')).filter((f) => f.endsWith('.cpp')).map((f) => `src/web/${f}`), 'src/ota/ota.cpp'];

// What reads the content of a request: each ends in receivePiece() (src/web/http.cpp).
const READS = /\b(receivePiece|receiveAll|readBody|readJson|readScreenConfig|storeAnimation)\(/;

// { "PUT /api/screen": { handler, content } } from the registrations, with the names of dashcore's routes.
function routes() {
  const names = Object.fromEntries([...read('lib/dashcore/src/dashcore/request_guard.h')
    .matchAll(/constexpr const char\* (k\w+Route) = "([^"]+)"/g)].map(([, name, path]) => [name, path]));
  const out = {};
  for (const file of FILES) {
    for (const [, content, path, name, method, handler] of read(file)
      .matchAll(/\broute(WithContent)?\((?:s|server), (?:"([^"]+)"|dash::(\w+)), HTTP_(\w+), (?:\w+::)?(\w+)\);/g)) {
      out[`${method} ${path || names[name]}`] = { handler, content: !!content };
    }
  }
  return out;
}

// The text of every handler, by name.
function handlers() {
  const out = {};
  for (const file of FILES) {
    for (const [, name, body] of read(file).matchAll(/\nesp_err_t (\w+)\(httpd_req_t\* req\) \{\n(.*?)\n\}\n/gs)) out[name] = body;
  }
  return out;
}

test('every handler that reads the content of a request is registered as such', () => {
  const all = routes();
  const bodies = handlers();
  assert.ok(Object.keys(all).length > 45, `${Object.keys(all).length} routes were found`);
  for (const [route, { handler, content }] of Object.entries(all)) {
    assert.ok(bodies[handler], `the text of ${handler} was found`);
    assert.equal(READS.test(bodies[handler]), content, `${route} (${handler})`);
  }
});

test('the content is only read where it is compared with the code', () => {
  for (const file of FILES) {
    const n = (read(file).match(/httpd_req_recv\(/g) || []).length;
    assert.equal(n, file === 'src/web/http.cpp' ? 1 : 0, file);
  }
});

// Storing takes seconds, and the logs go on meanwhile: they have to count again once it is there (docs/hardening.md, finding 57).
test('whoever makes the logs give room lets them count again afterwards', () => {
  let found = 0;
  for (const file of FILES) {
    const text = read(file);
    const at = text.indexOf('logs::makeRoom(');
    if (at < 0) continue;
    found++;
    const declared = text.indexOf('const logs::RoomChanges changes;');
    assert.ok(declared >= 0 && declared < at, file);
  }
  assert.equal(found, 2);
});

test('the mock server has the same list', () => {
  const firmware = Object.entries(routes()).filter(([, r]) => r.content).map(([route]) => route);
  assert.deepEqual([...WITH_CONTENT].sort(), firmware.sort());
});

// A request that is refused for one of its fields has changed nothing (docs/web-api.md, Security).
test('a handler has checked all of a request before it uses any of it', () => {
  const CHANGES = /\b(requests\.\w+\.store|updateConfig(Later)?|saveScreen|changeProfiles|writeFileAtomic|removeFile|request[A-Z]\w+)\(/;
  let some = 0;
  for (const [name, body] of Object.entries(handlers())) {
    const first = body.search(CHANGES);
    const refusals = body.lastIndexOf('"400 Bad Request"');
    if (first < 0 || refusals < 0) continue;
    some += 1;
    // What the change itself refuses comes after it, and says so with `err`.
    const after = [...body.slice(first).matchAll(/"400 Bad Request", ([^)]*)\)/g)].map((m) => m[1]).filter((text) => text !== 'err');
    assert.deepEqual(after, [], name);
  }
  assert.ok(some >= 5, `${some} handlers were looked at`);
});

test('the mock server changes nothing for a request that it refuses', async () => {
  const dash = await startDashboard();
  try {
    const call = async (method, body) => {
      const res = await dash.real(`${dash.base}/api/device`, { method, headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body) });
      return { status: res.status, json: await res.json() };
    };
    const { json: before } = await call('GET');
    for (const wrong of [{ touch: 'yes' }, { hot: { limitC: 5 } }, { motion: { turn: 999 } }, { rotation: 9 }, { brightness: 300 }]) {
      assert.equal((await call('PUT', { brightness: 12, rotation: 2, ...wrong })).status, 400, JSON.stringify(wrong));
      assert.deepEqual((await call('GET')).json, before, JSON.stringify(wrong));
    }
    assert.equal((await call('PUT', { brightness: 12, rotation: 2 })).json.brightness, 12);
  } finally {
    dash.stop();
  }
});
