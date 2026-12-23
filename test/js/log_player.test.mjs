// Playing a log (tools/log_player.mjs): on the mock server, and as lines for the simulator (tools/replay_log.mjs).

import assert from 'node:assert/strict';
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { test } from 'node:test';

import { LogPlayer, openLog, speedOf } from '../../tools/log_player.mjs';
import { linesFor } from '../../tools/replay_log.mjs';
import { logEncoder, logFileStart, readLog } from '../../web/js/model/log_file.js';
import { until } from './fake_browser.mjs';
import { startDashboard } from './mock_dashboard.mjs';

const VALUES = [['rpm', 0], ['afr', 2], ['g_lat', 2], ['768:Knock', 0]].map(([key, decimals]) => ({ key, label: key, unit: '', decimals }));

// Two seconds, five silent ones, and two seconds more; from a minute after the start.
function file() {
  const e = logEncoder();
  e.head({ everyMs: 100, profile: 'Test', values: VALUES });
  for (let i = 0; i < 20; i++) e.sample(60000 + i * 100, [1000 + i, i === 3 ? null : 14.7, 0.5, i]);
  for (let i = 0; i < 20; i++) e.sample(67000 + i * 100, [3000 + i, 12.5, -0.5, 0]);
  e.mark({ ms: 60550, kind: 'hand', text: '' });
  return Uint8Array.from([...logFileStart({ id: 3, kind: 'saved', from: 0, to: 0, start: null }), ...e.take()]);
}

test('a log plays at its own speed or faster, by way of every sample', () => {
  const log = readLog(file());
  const player = new LogPlayer(log, { begin: 1000, loop: false });
  assert.deepEqual([...player.advance(900)], []);
  assert.equal(player.values().rpm, null, 'it has not begun');
  assert.deepEqual([...player.advance(1000)], [0]);
  assert.deepEqual([...player.advance(1250)], [100, 200]);
  assert.deepEqual(player.values(), { rpm: 1002, afr: 14.7, g_lat: 0.5, '768:Knock': 2 });
  assert.equal([...player.advance(4000)].length, 17);
  assert.equal(player.values().rpm, null, 'the ECU was silent');
  [...player.advance(8000)];
  assert.equal(player.values().rpm, 3000);
  assert.equal(player.ended(8000), false);
  [...player.advance(20000)];
  assert.ok(player.ended(20000));
  const fast = new LogPlayer(log, { begin: 0, speed: 10, loop: false });
  assert.equal([...fast.advance(100)].length, 11, 'a second of the log');
  assert.deepEqual(player.marks(500, 600).map((m) => m.ms), [60550]);
});

test('after the end it begins again, on a clock that only goes on', () => {
  const player = new LogPlayer(readLog(file()), { speed: 1 });
  const all = [...player.advance(20000)];
  assert.ok(all.length > 80);
  for (let i = 1; i < all.length; i++) assert.ok(all[i] > all[i - 1]);
  assert.equal(all[40], player.length);
});

test('the lines for the simulator: only what changed, and it is silent when the ECU was', () => {
  const player = new LogPlayer(readLog(file()), { loop: false });
  const before = {};
  const at = (now) => { [...player.advance(now)]; return linesFor(player, before); };
  assert.deepEqual(at(0), ['start', 'set rpm 1000', 'set afr 14.70']);
  assert.deepEqual(at(100), ['set rpm 1001']);
  assert.deepEqual(at(300), ['set rpm 1003'], 'a value that is not there keeps its last one');
  assert.deepEqual(at(3500), ['stop']);
  assert.deepEqual(at(4000), []);
  assert.deepEqual(at(7000), ['start', 'set rpm 3000', 'set afr 12.50']);
});

test('a speed that cannot be is refused', () => {
  assert.equal(speedOf('2.5'), 2.5);
  for (const wrong of ['0', '-1', 'x', '1000']) assert.throws(() => speedOf(wrong), /number of times as fast/);
});

test('the mock server plays it: the values, silence, and "--" for what is not in the log', async () => {
  const folder = mkdtempSync(join(tmpdir(), 'dash-log-'));
  const path = join(folder, 'drive.mxlog');
  writeFileSync(path, file());
  assert.equal(openLog(path).times.length, 40);
  const dash = await startDashboard({ options: [`--replay=${path}`, '--speed=5'] });
  try {
    const seen = new Set();
    const { live } = await (await dash.real(`${dash.base}/api/info`)).json();
    const { values } = await (await dash.real(`${dash.base}/api/catalog`)).json();
    const at = (key) => values.findIndex((v) => v.key === key);
    const ws = new WebSocket(`${dash.base.replace('http', 'ws')}/ws`);
    await new Promise((resolve, reject) => { ws.onopen = resolve; ws.onerror = reject; });
    ws.send(JSON.stringify({ t: 'key', key: live }));
    ws.onmessage = ({ data }) => {
      const m = JSON.parse(data);
      if (m.t !== 'live') return;
      assert.equal(m.demo, false);
      assert.equal(m.v[at('tps')], null, 'not in the log');
      const rpm = m.v[at('rpm')];
      seen.add(rpm === null ? 'silent' : Math.floor(rpm / 1000));
    };
    await until(() => seen.has('silent') && seen.has(1) && seen.has(3), 'all of the log');
    ws.close();
  } finally {
    dash.stop();
    rmSync(folder, { recursive: true });
  }
});
