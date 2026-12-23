// The log files (web/js/model/log_file.js), against the examples that the firmware's tests write too, and what the page makes of
// them: the graph's lines (log_view.js), the CSV and the correction map (log_use.js), and the settings (log_settings.js).

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { root } from '../../tools/cli.mjs';
import { makeLogTrace } from '../../tools/log_trace.mjs';
import { NEW_MAP, correctionMap } from '../../web/js/model/correction_map.js';
import { MAX_LOG_BYTES, MOST_LOG_NUMBERS, logEncoder, logFileStart, readLog } from '../../web/js/model/log_file.js';
import { LOG_DEFAULTS, MAX_LOG_VALUES, draftWithLog, logKeys, logOf, setLog } from '../../web/js/model/log_settings.js';
import { logCsv, mapOfLog } from '../../web/js/model/log_use.js';
import {
  clockText, firstLines, indexAt, linePath, logFileName, logTitle, moved, rangeIn, sampleAt, scaleFor, timeTicks, zoomed,
} from '../../web/js/model/log_view.js';
import { isUsed, removeDifference, usedKeys } from '../../web/js/model/own_values.js';

const cpp = (name) => readFileSync(join(root, 'lib/dashcore/src/dashcore', name), 'utf8');
const INFO = { id: 7, kind: 'recorded', from: 0, to: 0 };
const RPM = { key: 'rpm', label: 'RPM', unit: 'rpm', decimals: 0 };
const join2 = (...parts) => Uint8Array.from(parts.flatMap((p) => [...p]));

// A log of samples [[ms, values]], as a file.
function fileOf(values, samples, { info = {}, everyMs = 100, marks = [], gaps = [] } = {}) {
  const e = logEncoder();
  e.head({ everyMs, profile: 'Test', values });
  for (const [ms, v] of samples) e.sample(ms, v);
  for (const m of marks) e.mark(m);
  for (const g of gaps) e.gap(...g);
  return join2(logFileStart({ ...INFO, ...info }), e.take());
}
function crc32(bytes) {
  let crc = 0xffffffff;
  for (const byte of bytes) {
    crc ^= byte;
    for (let i = 0; i < 8; i++) crc = (crc >>> 1) ^ (crc & 1 ? 0xedb88320 : 0);
  }
  return (crc ^ 0xffffffff) >>> 0;
}
const times = (n, every = 100) => Array.from({ length: n }, (_, i) => i * every);

test('the shared examples are up to date (node tools/log_trace.mjs)', () => {
  assert.deepEqual(JSON.parse(readFileSync(join(root, 'test/fixtures/logs.json'), 'utf8')), JSON.parse(JSON.stringify(makeLogTrace())));
});

test('a name that is too long is cut, as the dashboard does: the rest of the log can still be read', () => {
  const longest = `${'x'.repeat(255)}é`;
  for (const more of ['', 'y'.repeat(300), 'y'.repeat(70000)]) {
    const values = Array.from({ length: MAX_LOG_VALUES }, (_, i) => ({ key: `k${i}`, label: longest + more, unit: longest + more, decimals: 0 }));
    const file = fileOf(values, [[0, values.map(() => 1)]], { info: { firmware: longest + more }, marks: [{ ms: 0, kind: 'hand', text: longest + more }] });
    const log = readLog(file);
    assert.equal(log.damaged, false);
    assert.equal(log.values.length, MAX_LOG_VALUES);
    assert.deepEqual([log.values[0].label, log.marks[0].text, log.info.firmware], Array(3).fill('x'.repeat(255)));
  }
});

test('the examples are read as they were written', () => {
  for (const f of makeLogTrace().files) {
    const log = readLog(Uint8Array.from(Buffer.from(f.start + f.blocks, 'hex')));
    assert.equal(log.damaged, false, f.name);
    assert.equal(log.info.id, f.info.id);
    assert.equal(log.info.kind, f.info.kind);
    let head = null;
    const wanted = [];
    for (const s of f.steps) {
      if (s.head) head = s.head;
      if (s.values) wanted.push([s.ms, head.values.map((v, i) => [v, s.values[i]])]);
    }
    assert.deepEqual([...log.times], wanted.map(([ms]) => ms), f.name);
    wanted.forEach(([, values], at) => {
      for (const [v, x] of values) {
        const { data } = log.values.find((c) => c.key === v.key && c.decimals === v.decimals);
        const near = Math.abs(data[at] - x) <= 0.5 * 10 ** -v.decimals + Math.abs(x) * 1e-6;
        assert.ok(x === null || Math.abs(x) > 1e30 ? true : near, `${f.name}: ${v.key} at ${at}: ${data[at]} for ${x}`);
        if (x === null) assert.ok(Number.isNaN(data[at]));
      }
    });
    assert.deepEqual(log.marks.map((m) => m.text), f.steps.filter((s) => s.mark).map((s) => s.mark.text));
    assert.deepEqual(log.gaps.map((g) => [g.from, g.to]), f.steps.filter((s) => s.gap).map((s) => s.gap));
  }
});

test('half a file is read up to there, and a damaged piece is left out', () => {
  const e = logEncoder();
  e.head({ everyMs: 100, profile: '', values: [RPM] });
  const blocks = [];
  for (let part = 0; part < 5; part++) {
    for (let i = 0; i < 10; i++) e.sample(part * 1000 + i * 100, [1000 + part]);
    blocks.push(Uint8Array.from(e.take()));
  }
  const start = logFileStart(INFO);
  const whole = join2(start, ...blocks);
  assert.equal(readLog(whole).times.length, 50);
  assert.equal(readLog(whole).damaged, false);
  for (const cut of [1, 5, blocks[4].length - 1]) {
    const log = readLog(whole.slice(0, whole.length - cut));
    assert.equal(log.times.length, 40, `${cut} bytes less`);
    assert.equal(log.damaged, true);
  }
  const hurt = whole.slice();
  hurt[start.length + blocks[0].length + 12] ^= 0xff;
  const log = readLog(hurt);
  assert.equal(log.times.length, 40);
  assert.equal(log.damaged, true);
  assert.ok(![...log.values[0].data].includes(1001), 'the second piece is gone');
});

test('what is no log, or a newer one, says so', () => {
  assert.throws(() => readLog(new Uint8Array(0)), /not a log of a dashboard/);
  assert.throws(() => readLog(new TextEncoder().encode('{"version":1}')), /not a log of a dashboard/);
  assert.throws(() => readLog({ length: MAX_LOG_BYTES + 1 }), /too large/);
  const start = logFileStart(INFO);
  assert.throws(() => readLog(start.slice(0, 8)), /damaged: nothing in it can be read/);
  // The version is the first byte of the first block (after LG, its type and its length); it only counts with the right checksum.
  const newer = start.slice();
  newer[13] = 99;
  assert.throws(() => readLog(newer), /damaged/);
  new DataView(newer.buffer).setUint32(newer.length - 4, crc32(newer.slice(10, -4)), true);
  assert.throws(() => readLog(newer), /made by a newer version/);
  const e = logEncoder();
  e.head({ everyMs: 100, profile: '', values: [RPM] });
  assert.equal(readLog(join2(start, e.take())).times.length, 0);
});

test('a file that was made to do harm ends with a message or with what is good, and quickly', () => {
  const good = fileOf([RPM], times(200).map((ms) => [ms, [1000 + ms]]));
  let seed = 12345;
  const random = (n) => { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return seed % n; };
  const began = performance.now();
  for (let round = 0; round < 400; round++) {
    const bytes = good.slice();
    for (let i = 0; i <= random(6); i++) bytes[random(bytes.length)] = random(256);
    try {
      const log = readLog(bytes);
      assert.ok(log.times.length <= 200);
      for (let i = 1; i < log.times.length; i++) assert.ok(log.times[i] > log.times[i - 1]);
    } catch (e) {
      assert.match(e.message, /^This (is not a|log|file)/);
    }
  }
  // Bytes that seem to begin a large block everywhere.
  const nasty = new Uint8Array(4 * 1024 * 1024);
  nasty.set(good.slice(0, 8));
  for (let i = 8; i + 1 < nasty.length; i += 2) { nasty[i] = 0x4c; nasty[i + 1] = 0x47; }
  assert.throws(() => readLog(nasty), /damaged/);
  assert.ok(performance.now() - began < 20000);
});

test('a small file that would take all of the memory is refused, and the longest drive is not', () => {
  // Values that stand still cost two bytes a sample; every other one that the file names has a place for each of them too.
  const heads = Array.from({ length: 8 }, (_, h) => Array.from({ length: 24 }, (_, i) => ({ key: `${h}:${i}`, label: 'x', unit: '', decimals: 0 })));
  const e = logEncoder();
  for (const values of heads) e.head({ everyMs: 1, profile: '', values });
  e.head({ everyMs: 1, profile: '', values: [heads[0][0]] });
  const most = Math.floor(MOST_LOG_NUMBERS / 192);
  const parts = [];
  const fill = (from, to) => {
    for (let ms = from; ms < to; ms++) {
      e.sample(ms, [5]);
      if (ms % 20000 === 0) parts.push(e.take());
    }
    parts.push(e.take());
    return Uint8Array.from(Buffer.concat([logFileStart(INFO), ...parts]));
  };
  const small = fill(1, most);
  assert.ok(small.length < 400 * 1024);
  assert.equal(readLog(small).times.length, most - 1);
  const began = performance.now();
  assert.throws(() => readLog(fill(most, most + 10)), { name: 'Error', message: `This log is too large to open: 192 values, more than ${most} times each.` });
  assert.ok(performance.now() - began < 5000);
  // 8 MB is the most that is kept: a drive of over six hours with 24 values, 20 times a second.
  assert.ok(MOST_LOG_NUMBERS > 2 * 24 * 20 * 3600 * 6);
});

test('names from a file stay texts, and never become a formula', () => {
  const values = [{ key: 'x', label: '=HYPERLINK("http://x")', unit: '<img src=x>', decimals: 1 }, { key: 'y', label: 'CLT;=1+1', unit: '', decimals: 0 }];
  const log = readLog(fileOf(values, [[0, [-1.5, 2]], [100, [null, 3]]], { marks: [{ ms: 100, kind: 'hand', text: 'Mark 1;=2+3' }] }));
  const lines = logCsv(log).join('').replace('\ufeff', '').trimEnd().split('\r\n');
  assert.equal(lines.length, 3);
  // As a spreadsheet takes them apart: on commas, and on semicolons without a look at the quotes.
  for (const line of [lines[0], lines[2]]) {
    const cells = [...line.matchAll(/("(?:[^"]|"")*"|[^,]*)(?:,|$)/g)].map((m) => m[1].replace(/^"/, ''));
    for (const cell of [...cells, ...line.split(';')]) assert.ok(!/^[=+@]/.test(cell), line);
  }
  assert.equal(lines[1].split(',')[1], '-1.5', 'a number below 0 stays one');
});

test('the CSV: a line for each sample, with the marks', () => {
  const samples = [[60000, [850, 14.7]], [60100, [900, null]], [60200, [950, 14.25]]];
  const values = [RPM, { key: 'afr', label: 'AFR', unit: '', decimals: 2 }];
  const plain = readLog(fileOf(values, samples, { marks: [{ ms: 60050, kind: 'alarm', text: 'CLT > 105 °C, high' }] }));
  assert.equal(logCsv(plain).join(''), '\ufeffTime (s),RPM (rpm),AFR,Marks\r\n0.00,850,14.70,\r\n0.10,900,,"CLT > 105 °C, high"\r\n0.20,950,14.25,\r\n');
  // In the unit that was chosen on the page.
  const shown = logCsv(plain, { showOf: (v) => ({ label: v.label, unit: 'x', decimals: 1, shown: (n) => n * 2 }) }).join('').split('\r\n');
  assert.equal(shown[0], '\ufeffTime (s),RPM (x),AFR (x),Marks');
  assert.equal(shown[1], '0.00,1700.0,29.4,');
});

test('the map of a log is the one that the dashboard makes of the same values', () => {
  const keys = ['rpm', 'tps', 'afr', 'afr_target', 'clt'];
  const values = keys.map((key) => ({ key, label: key, unit: '', decimals: 2 }));
  const samples = times(3000).map((ms) => [ms, [2000 + 1500 * Math.sin(ms / 9000), 30 + 25 * Math.sin(ms / 14000), 14 + Math.sin(ms / 5000), 14.7, ms < 20000 ? 40 : 90]
    .map((v) => Math.round(v * 100) / 100)]);
  const { cells, missing } = mapOfLog(readLog(fileOf(values, samples)));
  const live = correctionMap(NEW_MAP, { measured: 'afr', target: 'afr' });
  for (const [ms, [across, up, measured, target, warm]] of samples) live.step({ across, up, measured, target, trim: null, warm }, ms);
  assert.deepEqual(cells, live.cells);
  assert.deepEqual(missing, []);
  assert.ok(cells.some((c) => c.count > 20));
  // Without the wanted mixture there is no correction, but what was measured still counts.
  const less = mapOfLog(readLog(fileOf(values.slice(0, 3), samples.map(([ms, v]) => [ms, v.slice(0, 3)]))));
  assert.deepEqual(less.missing, ['afr_target']);
  assert.ok(less.cells.some((c) => c.count > 20 && !c.corrected));
});

test('a part of the log: zooming around a time, and never past the ends', () => {
  const whole = { from: 1000, to: 101000 };
  assert.deepEqual(zoomed(whole, whole, 0.5, 26000), { from: 13500, to: 63500 });
  assert.deepEqual(zoomed({ from: 13500, to: 63500 }, whole, 100), whole);
  const close = zoomed(whole, whole, 1e-9, 1000);
  assert.deepEqual(close, { from: 1000, to: 2000 });
  assert.deepEqual(moved({ from: 1000, to: 2000 }, whole, -500), { from: 1000, to: 2000 });
  assert.deepEqual(moved({ from: 1000, to: 2000 }, whole, 1e9), { from: 100000, to: 101000 });
  assert.equal(indexAt([10, 20, 30], 20), 1);
  assert.equal(indexAt([10, 20, 30], 31), 3);
});

test('a line: every peak shows, and a pause of the ECU is no straight line', () => {
  const samples = times(10000).map((ms) => [ms, [ms === 500000 ? 9000 : 1000]]);
  const log = readLog(fileOf([RPM], samples));
  const [value] = log.values;
  const view = { from: 0, to: 999900 };
  const box = { x: 0, y: 0, w: 300, h: 100 };
  const range = rangeIn(log, value, view);
  assert.deepEqual(range, { min: 1000, max: 9000 });
  const d = linePath(log, value, view, { min: 1000, max: 9000 }, box);
  assert.ok(d.length < 300 * 2 * 16, 'not every sample of a long log');
  assert.ok(/ 0\.0(L|$)/.test(d), 'the peak of one sample is there');
  assert.equal(d.match(/M/g).length, 1);
  const paused = readLog(fileOf([RPM], [...times(20), ...times(20).map((t) => t + 30000)].map((ms) => [ms, [ms < 1000 ? 1000 : null]].map((x) => x))));
  const broken = readLog(fileOf([RPM], [...times(20), ...times(20).map((t) => t + 30000)].map((ms) => [ms, [1000 + ms / 10]])));
  assert.equal(linePath(broken, broken.values[0], { from: 0, to: 32000 }, { min: 0, max: 5000 }, box).match(/M/g).length, 2);
  assert.equal(rangeIn(paused, paused.values[0], { from: 30000, to: 32000 }), null);
  assert.equal(sampleAt(broken, 1930), 19);
  assert.equal(sampleAt(broken, 15000), -1, 'nothing was logged there');
  // A value that never moved has a scale too.
  const still = scaleFor({ min: 88, max: 88 }, 0);
  assert.ok(still.min < 88 && still.max > 88);
});

test('the times below the graph are round, from the start of the log', () => {
  assert.deepEqual(timeTicks({ from: 3000, to: 63000 }, 3000, 5).map((t) => [t.ms, t.text]), [[3000, '0:00'], [18000, '0:15'], [33000, '0:30'], [48000, '0:45'], [63000, '1:00']]);
  assert.deepEqual(timeTicks({ from: 0, to: 1000 }, 0, 3).map((t) => t.text), ['0:00.0', '0:00.5', '0:01.0']);
  const hour = 3600000;
  assert.deepEqual(timeTicks({ from: 0, to: 14 * hour }, 0, 5).map((t) => t.text), ['0:00', '3:00:00', '6:00:00', '9:00:00', '12:00:00'], 'also of a very long drive');
  assert.ok(timeTicks({ from: 0, to: 1190 * hour }, 0, 5).length <= 6);
  assert.equal(clockText(3723000), '1:02:03');
  assert.equal(clockText(59960, true), '1:00.0');
});

test('a log is called after its number: the dashboard has no date of its own', () => {
  assert.equal(logTitle({ id: 12, from: 5000 }), 'Log 12');
  assert.equal(logFileName({ id: 12, from: 5000 }), 'log-12');
});

test('it begins with the values that say most, and only with those that are there', () => {
  const values = ['clt', 'map', 'rpm', 'batt', 'oil_temp', 'tps'].map((key) => ({ key, label: key, unit: '', decimals: 0 }));
  const log = readLog(fileOf(values, times(5).map((ms) => [ms, [80, 100, 900, null, 70, 5]])));
  assert.deepEqual(firstLines(log).map((i) => log.values[i].key), ['rpm', 'tps', 'map', 'clt']);
});

test('the settings: as the firmware has them, and nothing in the file while all is as usual', () => {
  const plan = cpp('log_plan.h');
  assert.match(plan, new RegExp(`minutes = ${LOG_DEFAULTS.minutes};`));
  assert.match(plan, new RegExp(`rate = ${LOG_DEFAULTS.rate};`));
  assert.match(plan, new RegExp(`maxMB = ${LOG_DEFAULTS.maxMB};`));
  const cfg = { values: [{ key: 'rpm' }, { key: 'afr', enabled: false }, { key: 'clt', enabled: true }] };
  assert.deepEqual(logOf(cfg), LOG_DEFAULTS);
  assert.deepEqual(logKeys(cfg), ['rpm', 'clt']);
  setLog(cfg, logOf(cfg));
  assert.ok(!('log' in cfg));
  setLog(cfg, { ...logOf(cfg), auto: false });
  assert.deepEqual(cfg.log, { auto: false, minutes: 15, rate: 10, maxMB: 4, touch: true });
  assert.deepEqual(logOf({ log: { auto: 'no', minutes: 7, rate: 100, maxMB: 0, values: ['a', 'a', '', 3, ...Array.from({ length: 40 }, (_, i) => `v${i}`)] } }),
    { auto: true, minutes: 15, rate: 20, maxMB: 1, touch: true, values: ['a', ...Array.from({ length: MAX_LOG_VALUES - 1 }, (_, i) => `v${i}`)] });
});

test('a difference that goes, goes from the logs too; a signal in them is decoded', () => {
  const cfg = { values: [{ key: 'rpm' }], pages: [], differences: [{ id: 1, a: 'afr', b: 'afr_target' }], log: { ...LOG_DEFAULTS, values: ['rpm', 'diff1', '768:Knock', 'g_lat'] } };
  assert.ok(usedKeys(cfg).includes('768:Knock'));
  assert.ok(!usedKeys(cfg).includes('g_lat'));
  assert.equal(isUsed(cfg, 'diff1'), false, 'it is not on a page');
  removeDifference(cfg, 'diff1');
  assert.deepEqual(logOf(cfg).values, ['rpm', '768:Knock', 'g_lat']);
});

test('a draft of the Display tab gets the settings of the Logs tab, without what it took away', () => {
  const base = { values: [{ key: 'rpm' }], log: { ...LOG_DEFAULTS, values: ['rpm', 'diff1'] } };
  const stored = { base, draft: { values: [{ key: 'rpm' }, { key: 'clt' }], log: { ...LOG_DEFAULTS, values: ['rpm'] } }, selected: 1 };
  const next = draftWithLog(stored, { log: { ...LOG_DEFAULTS, minutes: 30, values: ['rpm', 'diff1', 'tps'] } });
  assert.deepEqual(next.draft.log.values, ['rpm', 'tps']);
  assert.equal(next.draft.log.minutes, 30);
  assert.deepEqual(next.base.log.values, ['rpm', 'diff1', 'tps']);
  assert.equal(next.draft.values.length, 2, 'the rest of the draft stays');
  assert.equal(next.selected, 1);
  assert.equal(draftWithLog(null, {}), null);
});
