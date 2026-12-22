// The code of a request says what its content must be (docs/web-api.md, Security), and the firmware
// compares the two while a handler reads it. So a handler that reads it has to say so
// (web::routeWithContent), and may not get at it in another way.

import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { root } from '../../tools/cli.mjs';
import { WITH_CONTENT } from '../../tools/mock_access.mjs';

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

test('the mock server has the same list', () => {
  const firmware = Object.entries(routes()).filter(([, r]) => r.content).map(([route]) => route);
  assert.deepEqual([...WITH_CONTENT].sort(), firmware.sort());
});
