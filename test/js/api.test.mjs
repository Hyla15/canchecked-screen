import { test, mock } from 'node:test';
import assert from 'node:assert/strict';
import { repeat, requestInit } from '../../web/js/api.js';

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
