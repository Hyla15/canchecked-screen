// What an upload costs the logs, on the mock server with a storage that is almost full: nothing when it goes wrong, and only
// the logs that are in the way when it is stored. The firmware's side: test/test_upload_room, and the order in which it does things.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { after, before, test } from 'node:test';

import { root } from '../../tools/cli.mjs';
import { startDashboard } from './mock_dashboard.mjs';

let dash;
before(async () => { dash = await startDashboard({ options: ['--free=80'] }); });
after(() => dash.stop());

const call = async (method, path, body) => {
  const res = await fetch(path, { method, headers: { 'Content-Type': 'application/octet-stream' }, body });
  return { status: res.status, json: await res.json() };
};
const ids = async () => (await call('GET', '/api/logs')).json.logs.map((l) => l.id);
const picture = async () => new Uint8Array(await (await fetch('/api/startup/raccoon')).arrayBuffer());

test('a picture that is no good costs no log', async () => {
  const had = await ids();
  const bad = (await picture()).slice();
  assert.ok(bad.length > 16 * 1024, 'more than there is room for');
  bad.fill(0xff, 40);
  const res = await call('PUT', '/api/background/1', bad);
  assert.equal(res.status, 400);
  assert.deepEqual(await ids(), had);
});

test('what cannot fit without any log either costs none', async () => {
  const had = await ids();
  const res = await call('PUT', '/api/profiles/file?id=me442&name=source.dbc', new Uint8Array(4 * 1024 * 1024));
  if (res.status !== 507) return assert.fail(`${res.status}: there is room for 4 MB, so this test shows nothing`);
  assert.match(res.json.error, /^Not enough room on the dashboard \(\d+ KB free\)/);
  assert.deepEqual(await ids(), had);
});

test('the files that the dashboard reads in one piece may not be as large as the others', async () => {
  const had = await ids();
  for (const [name, size, says] of [['mapping.json', 512, '512 KB'], ['profile.json', 512, '512 KB'], ['source.dbc', 4096, '4 MB']]) {
    const res = await call('PUT', `/api/profiles/file?id=me442&name=${name}`, new Uint8Array(size * 1024 + 1));
    assert.deepEqual([res.status, res.json.error], [413, `The file is larger than ${says}, too large for the dashboard.`]);
  }
  assert.deepEqual(await ids(), had);
  const firmware = readFileSync(join(root, 'src/web/api_profiles.cpp'), 'utf8');
  assert.match(firmware, /kMaxWholeBytes = 512 \* 1024;/);
});

test('a good one is stored, and the page hears which logs made way', async () => {
  const had = await ids();
  const res = await call('PUT', '/api/background/1', await picture());
  assert.equal(res.status, 200);
  const now = await ids();
  assert.ok(now.length < had.length);
  assert.ok(now.every((id) => had.includes(id)));
});

test('the firmware makes room once the content is known to be good, and only looks before that', () => {
  const source = (name) => readFileSync(join(root, 'src', name), 'utf8');
  const http = source('web/http.cpp');
  assert.ok(http.includes('logs::canMakeRoom('));
  assert.ok(!http.includes('logs::makeRoom('));
  const upload = source('web/animation_upload.cpp');
  const order = ['checkUpload(', 'receiveAll(', 'checkUploadedAnim(', 'logs::makeRoom(', 'writeFileAtomic('].map((what) => upload.lastIndexOf(what));
  assert.ok(order.every((at) => at > 0), String(order));
  assert.deepEqual(order, [...order].sort((a, b) => a - b));
});
