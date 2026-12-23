// The files that the page loads later (web/js/model/later.js).

import assert from 'node:assert/strict';
import { test } from 'node:test';

import { LaterFiles } from '../../web/js/model/later.js';

const LISTS = ['/js/a.js /js/b.js,/js/c.js,/js/pages/display.js', '/js/a.js,/js/pages/logs.js'];

// Files that come when the test says so.
function slow() {
  const asked = [];
  const waiting = new Map();
  return {
    asked,
    get: (path) => {
      asked.push(path);
      return new Promise((resolve, reject) => { waiting.set(path, { resolve, reject }); });
    },
    async end(how, path) {
      waiting.get(path)[how](how === 'reject' ? new Error('gone') : undefined);
      await new Promise((r) => { setImmediate(r); });
    },
    come(path) { return this.end('resolve', path); },
    fail(path) { return this.end('reject', path); },
  };
}

test('a tab: the files of a step together, the next step after them', async () => {
  const files = slow();
  let there = false;
  new LaterFiles(LISTS, files.get).load('display').then(() => { there = true; });
  assert.deepEqual(files.asked, ['/js/a.js', '/js/b.js']);
  await files.come('/js/b.js');
  assert.equal(files.asked.length, 2, 'c.js may need a.js');
  await files.come('/js/a.js');
  await files.come('/js/c.js');
  assert.deepEqual(files.asked.slice(2), ['/js/c.js', '/js/pages/display.js']);
  assert.equal(there, false);
  await files.come('/js/pages/display.js');
  assert.equal(there, true);
});

test('a tab of which a file does not come: an error, and it can be asked for again', async () => {
  let gone = true;
  const asked = [];
  const later = new LaterFiles(LISTS, async (path) => {
    asked.push(path);
    if (gone && path === '/js/c.js') throw new Error('gone');
  });
  await assert.rejects(later.load('display'), /gone/);
  assert.ok(!asked.includes('/js/pages/display.js'), 'nothing that needs it is asked for');
  gone = false;
  await later.load('display');
  assert.equal(asked.at(-1), '/js/pages/display.js');
});

test('a tab without a list: nothing to load first', async () => {
  await new LaterFiles([], () => assert.fail()).load('display');
});

test('all of them quietly: one at a time, and only once', async () => {
  const files = slow();
  const later = new LaterFiles(LISTS, files.get);
  const all = later.loadAll();
  assert.equal(later.loadAll(), all, 'it is busy');
  for (const path of ['/js/a.js', '/js/b.js', '/js/c.js', '/js/pages/display.js', '/js/a.js', '/js/pages/logs.js']) {
    assert.equal(files.asked.at(-1), path);
    await files.come(path);
  }
  assert.equal(files.asked.length, 6);
  assert.equal(await all, true);
  assert.equal(await later.loadAll(), true);
  assert.equal(files.asked.length, 6, 'they are there');
});

test('one that does not come ends it, until it is asked again', async () => {
  const files = slow();
  const later = new LaterFiles(LISTS, files.get);
  const all = later.loadAll();
  await files.come('/js/a.js');
  await files.fail('/js/b.js');
  assert.equal(await all, false);
  assert.equal(files.asked.length, 2);
  later.loadAll();
  assert.equal(files.asked.length, 3);
});
