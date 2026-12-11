import { test } from 'node:test';
import assert from 'node:assert/strict';
import { requestInit } from '../../web/js/api.js';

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
