// Noticing new firmware with another web page (web/js/model/page_build.js).

import assert from 'node:assert/strict';
import { test } from 'node:test';

import { buildOf, pageBuildWatcher } from '../../web/js/model/page_build.js';

test('the first fingerprint is the page itself', () => {
  const changed = pageBuildWatcher();
  assert.equal(changed('3f9c0a1b2d4e'), false);
  assert.equal(changed('3f9c0a1b2d4e'), false);
});

test('another fingerprint means a new page on the dashboard, and it stays new', () => {
  const changed = pageBuildWatcher();
  changed('3f9c0a1b2d4e');
  assert.equal(changed('77aa01bc9e10'), true);
  assert.equal(changed('77aa01bc9e10'), true);
  assert.equal(changed('3f9c0a1b2d4e'), false, 'the old firmware back (rolled back): this page fits again');
});

test('the page knows its own from its address, also when the dashboard has another from the start', () => {
  const own = buildOf('http://192.168.4.1/v/3f9c0a1b2d4e/js/app.js');
  assert.equal(own, '3f9c0a1b2d4e');
  for (const none of ['http://192.168.4.1/js/app.js', '/js/app.js', '', undefined]) assert.equal(buildOf(none), '');
  assert.equal(pageBuildWatcher(own)('3f9c0a1b2d4e'), false);
  assert.equal(pageBuildWatcher(own)('77aa01bc9e10'), true);
});

test('firmware without a fingerprint changes nothing', () => {
  const changed = pageBuildWatcher();
  assert.equal(changed(undefined), false);
  assert.equal(changed(''), false);
  assert.equal(changed('3f9c0a1b2d4e'), false, 'the first real one is still this page');
  assert.equal(changed(undefined), false);
  assert.equal(changed('77aa01bc9e10'), true);
});
