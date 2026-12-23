// Everything of the web page that reads a file or a message, with broken input: it may refuse it with a message for a person,
// but not fall over it, hang on it, or make something of it that the rest of the page cannot use. The firmware's side is
// test/test_fuzz. A failure says how to run that input again (fuzz_help.mjs); tools/fuzz.mjs runs this for longer.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { root } from '../../tools/cli.mjs';
import { FakeWebSocket, installBrowser } from './fake_browser.mjs';
import { damage, damageJson, damageText, damageValue, fuzz, noise, orRefuses } from './fuzz_help.mjs';
import { makeGif } from './gif_maker.mjs';
import { hexToBytes, decodeSignal, extractBits } from '../../web/js/dbc/decode.js';
import { parseCanId } from '../../web/js/dbc/can_id.js';
import { decodeDbcBytes, parseDbc, toSignalsLayer } from '../../web/js/dbc/parser.js';
import { LiveConnection } from '../../web/js/live.js';
import { decodeAnimation, encodeAnimation, firstFrameFile } from '../../web/js/model/boot_anim.js';
import { normalizeColdEngine } from '../../web/js/model/cold_engine.js';
import { NEW_MAP, mapKey, mapOptions } from '../../web/js/model/correction_map.js';
import { checkFirmware, compareVersions } from '../../web/js/model/firmware.js';
import { decodeGif } from '../../web/js/model/gif.js';
import { filesOf } from '../../web/js/model/item_art.js';
import { logEncoder, logFileStart, readLog } from '../../web/js/model/log_file.js';
import { logOf } from '../../web/js/model/log_settings.js';
import { logCsv, mapOfLog } from '../../web/js/model/log_use.js';
import { clockText, firstLines, indexAt, linePath, rangeIn, sampleAt, scaleFor, timeTicks } from '../../web/js/model/log_view.js';
import { differentMaps } from '../../web/js/model/map_items.js';
import { parseMarkdown } from '../../web/js/model/markdown.js';
import { motionOf } from '../../web/js/model/motion.js';
import { normalizePageRules } from '../../web/js/model/page_rules.js';
import { normalizeShiftLight } from '../../web/js/model/shift_light.js';
import { buildStartupAnimation } from '../../web/js/model/startup_upload.js';
import { safeCell } from '../../web/js/model/table_text.js';
import { backgroundFiles, makeBackup, readBackup } from '../../web/js/profile/backup.js';
import { exportedFiles, makeExport, readExport } from '../../web/js/profile/files.js';
import { makePageFile, openPage, planPage, readPageFile } from '../../web/js/profile/page_file.js';

const SCREEN = { w: 466, h: 466, round: true };
const fixture = (name) => new Uint8Array(readFileSync(join(root, 'test/fixtures', name)));
const profileJson = (id, name) => JSON.parse(readFileSync(join(root, 'profiles', id, name), 'utf8'));

const SMALL_DBC = `VERSION "1"

NS_ :
	CM_

BS_:

BU_: ECU

BO_ 768 Engine: 8 ECU
 SG_ RPM : 0|16@1+ (1,0) [0|8000] "rpm" Vector__XXX
 SG_ CLT : 16|16@0- (0.1,-40) [0|0] "\u00b0C" Vector__XXX
BO_ 2566834176 Wide: 8 ECU
 SG_ Switch M : 0|8@1+ (1,0) [0|0] "" Vector__XXX
 SG_ One m1 : 8|32@1- (1,0) [0|0] "V" Vector__XXX

CM_ "a file";
CM_ SG_ 768 RPM "0 - Oil
1 - Water";
VAL_ 768 RPM 1 "on" 0 "off" ;
SIG_VALTYPE_ 2566834176 One : 1;
`;

const picture = (color) => encodeAnimation({ width: 8, height: 6, frameMs: 100, frames: [new Uint16Array(48).fill(color), new Uint16Array(48).fill(7)] });
const place = { x: 100, y: 100, w: 120, h: 120 };
const alert = { when: 'above', limit: 7000, style: 'flash', color: '#FF0000', text: 'SHIFT', if: { key: 'clt', when: 'below', limit: 90 }, forMs: 500, keepMs: 1000, showMs: 2000, otherPages: false };

// display.json with everything in it.
const settings = () => ({
  schema: 1, activePage: 0, refresh: 5, pixelShift: true, units: { temperature: 'degF' },
  theme: { background: '#101010', value: '#FFEE00', label: '#808080', unit: '#BDBDBD', bar: '#9C9C9C', needle: '#FF4A1C' },
  gaugeLook: { design: 'ring', arc: 270, needle: 'thin', colors: { fill: '#00FF00' }, opacity: { track: 50 } },
  shiftLight: { enabled: true, rpm: 7000, shape: 'ring', style: 'dots' },
  coldEngine: { enabled: true, key: 'oil_temp', below: 70, rpm: 4000, color: '#378ADD' },
  startup: { animation: 'custom', seconds: 5, sweep: true },
  log: { auto: true, minutes: 30, rate: 20, maxMB: 8, touch: true, values: ['rpm', 'clt'] },
  values: [
    { key: 'rpm', label: 'Revs', unit: 'x', decimals: 1, peak: 'max', gaugeMin: 0, gaugeMax: 7500, alerts: [alert, { when: 'bit', bit: 3, style: 'number' }] },
    { key: '768:Oil pump', showIn: 'bar', gradient: { on: 'number', points: [{ at: 0, color: '#FF0000' }, { at: 5, color: '#00FF00' }] } },
    { key: 'diff2', enabled: false }, { key: 'clt', auto: false },
  ],
  differences: [{ id: 2, a: 'afr', b: 'afr_target' }],
  pageRules: [{ key: 'rpm', when: 'above', limit: 5000, page: 1, forMs: 100 }],
  pages: [
    {
      layout: 'custom', assign: 'auto', settings: {}, saved: { grid6: { assign: ['iat'] } },
      background: { type: 'picture', file: '4', darken: 30, animal: 'cat', animalSize: 2 },
      theme: { background: '#000000' }, gaugeLook: { design: 'classic' },
      custom: { mode: 'free', w: 466, h: 466, items: [
        { type: 'value', key: 'rpm', ...place, style: 'gauge', look: { design: 'zones' }, zoneLow: 10, zoneHigh: 90, middle: 5, labelAlign: 'left' },
        { type: 'value', key: 'diff2', ...place, style: 'both', look: { design: 'halves', opacity: { face: 40 } }, parts: [{}, { key: 'clt', gaugeMin: 1, gaugeMax: 9, color: '#112233' }] },
        { type: 'graph', key: 'oil_temp', helpKey: 'diff2', helpAt: 5, min: 0, max: 10, seconds: 20, ...place },
        { type: 'map', ...NEW_MAP, trim: '768:Trim', trimForm: 'percent0', low: 10, high: 20, goodAt: 14, targetAt: 14.7, ...place },
        { type: 'text', text: 'Hi', color: '#FFFFFF', ...place }, { type: 'icon', icon: 'oil', opacity: 50, ...place },
        { type: 'picture', file: '7', ...place }, { type: 'gmeter', range: 1, trail: 3, ...place }, { type: 'line', color: '#808080', x: 10, y: 10, w: 100, h: 2 },
        { type: 'clock', ...place }, { type: 'status', ...place },
      ] },
    },
    { layout: 'grid6', assign: ['rpm', '', 'clt'], settings: { bigBar: true, n: 3 }, styles: ['gauge'], labelAligns: ['left'], background: { type: 'gif', file: '9' } },
  ],
});

// ---- files -----------------------------------------------------------------------------------

test('a DBC', async () => {
  const good = Uint8Array.from(SMALL_DBC, (c) => c.charCodeAt(0));
  const large = [fixture('ME1_4.dbc'), fixture('ECUMaster_EMU_Black_CAN_stream.dbc')];
  const data = Uint8Array.from([1, 2, 3, 4, 250, 6, 255, 8]);
  await fuzz('a DBC', 700, (r, given) => {
    const bytes = given(r.oneIn(15) ? noise(r, 300) : damage(r, r.oneIn(20) ? r.of(large) : good));
    const layer = orRefuses(() => toSignalsLayer(parseDbc(decodeDbcBytes(bytes))));
    if (!layer) return;
    for (const m of layer.messages) {
      assert.ok(typeof m.name === 'string' && Array.isArray(m.signals));
      for (const s of m.signals) {
        const v = decodeSignal(data, r.below(9), s);
        assert.ok(v === null || Number.isFinite(v));
      }
    }
    JSON.stringify(layer);
  });
});

test('a profile from a file', async () => {
  const profile = profileJson('me442', 'profile.json');
  const mapping = { ...profileJson('me442', 'mapping.json'), overrides: [{ msg: 768, ext: false, signal: 'RPM', set: { factor: 2, unit: 'x' } }], manual: [{ msg: 1, ext: false, signal: 'Own', dlc: 8, def: { start: 0, len: 8, order: 'intel', signed: false, type: 'int', factor: 1, offset: 0, unit: '' } }] };
  const good = makeExport({ profile, mapping, dbcBytes: Uint8Array.from(SMALL_DBC, (c) => c.charCodeAt(0)), exportedAt: '2026-12-23T00:00:00Z' });
  await fuzz('a profile file', 700, (r, given) => {
    const text = given(damageJson(r, good));
    let data;
    try {
      data = readExport(text);
    } catch (e) {
      assert.ok(e.message, 'refused without a word');
      return;
    }
    JSON.stringify(exportedFiles(data, { id: 'x' }));
  });
});

test('a backup', async () => {
  const profile = profileJson('me442', 'profile.json');
  delete profile.source;
  const good = makeBackup({
    savedAt: '2026-12-23T00:00:00Z', firmware: '1.0.0', screen: settings(), device: { brightness: 100, rotation: 1, touch: true, motion: { filter: 'calm', turn: 5, levelled: true } }, active: profile.id,
    profiles: [makeExport({ profile, mapping: profileJson('me442', 'mapping.json'), exportedAt: '' })],
  });
  assert.equal(readBackup(JSON.stringify(good)).profiles.length, 1);
  await fuzz('a backup', 900, (r, given) => {
    const backup = orRefuses(() => readBackup(given(damageJson(r, good))));
    if (!backup) return;
    assert.ok(backup.savedAt.slice(0, 10) !== undefined && backup.profiles.every((p) => typeof p.profile.name === 'string'));
    assert.ok(backgroundFiles(backup.screen).every((id) => typeof id === 'string'));
    for (const p of backup.profiles) exportedFiles(p);
  });
});

test('a page from a file', async () => {
  const pictures = new Map([['4', picture(0xf800)], ['7', picture(0x001f)], ['9', picture(5)]]);
  const files = [0, 1].map((index) => makePageFile({ cfg: settings(), index, pictures, screen: SCREEN }));
  const dashboard = { layouts: ['grid6', 'big1small4'], screen: SCREEN };
  for (const f of files) assert.ok(readPageFile(JSON.stringify(f), dashboard));
  await fuzz('a page file', 900, (r, given) => {
    const file = orRefuses(() => readPageFile(given(damageJson(r, r.of(files))), dashboard));
    if (!file) return;
    const plan = planPage(file, settings(), (key) => key !== 'clt');
    const cfg = settings();
    const at = openPage(cfg, file, { alerts: plan.alerts.map((a) => a.id), files: new Map([...file.pictures.keys()].map((id) => [id, '3'])) });
    assert.equal(at, 2);
    const page = cfg.pages[at];
    assert.deepEqual(JSON.parse(JSON.stringify(page)), page, 'something that does not go into display.json');
    assert.ok(JSON.stringify(cfg).length < 200000, 'more than the dashboard takes');
    assert.equal(Object.getPrototypeOf(page.settings), Object.prototype);
    assert.ok(differentMaps(cfg).every((m) => typeof m.key === 'string'));
  });
});

test('a log', async () => {
  const values = [{ key: 'rpm', label: 'RPM', unit: 'rpm', decimals: 0 }, { key: 'tps', label: '=1+1', unit: '%', decimals: 1 }, { key: 'afr', label: 'AFR', unit: 'AFR', decimals: 2 }, { key: 'afr_target', label: 'T', unit: 'AFR', decimals: 1 }];
  const e = logEncoder();
  const blocks = [];
  for (const [everyMs, from] of [[100, 0], [50, 5000]]) {
    e.head({ everyMs, profile: 'Test', values });
    for (let i = 0; i < 40; i++) {
      e.sample(from + everyMs * i, [900 + i * 7, i / 3, i % 9 ? 14.7 : NaN, 14]);
      if (i % 20 === 19) blocks.push(...e.take());
    }
    e.mark({ ms: from + 2000, kind: 'alarm', text: '+HOT' });
    e.gap(from + 4000, 300);
  }
  const good = Uint8Array.from([...logFileStart({ id: 7, kind: 'recorded', from: 0, to: 0, firmware: '1.0.0' }), ...blocks, ...e.take()]);
  assert.ok(readLog(good).times.length > 40);
  await fuzz('a log', 900, (r, given) => {
    const broken = damage(r, good);
    if (r.oneIn(2)) rightChecksums(broken);
    const log = orRefuses(() => readLog(given(broken)));
    if (!log) return;
    assert.ok(log.times.every((t, i) => Number.isFinite(t) && (i === 0 || t >= log.times[i - 1])), 'the time goes back');
    for (const v of log.values) assert.equal(v.data.length, log.times.length);
    const cells = logCsv(log).join('').split(/\r\n/).slice(1, -1).flatMap((l) => l.split(','));
    assert.ok(cells.every((c) => !/^"?[=+@]/.test(c)), 'a formula');
    mapOfLog(log);
    if (!log.times.length) return;
    const whole = { from: log.times[0], to: log.times[log.times.length - 1] };
    sampleAt(log, r.below(5000));
    indexAt(log.times, r.below(5000));
    for (const v of firstLines(log).map((x) => log.values.find((y) => y === x || y.key === x || y.key === x?.key)).filter(Boolean)) {
      const range = rangeIn(log, v, whole);
      if (range) assert.ok(!/NaN|Infinity/.test(linePath(log, v, whole, scaleFor(range, v.decimals), { x: 0, y: 0, w: 300, h: 100 })), 'a line that cannot be drawn');
    }
    assert.ok(timeTicks(whole, whole.from, 6).length <= 20);
    clockText(whole.to);
  });
});

// The checksum of every block made right, so that what is behind it is read.
function rightChecksums(bytes) {
  for (let i = 8; i + 9 <= bytes.length; i++) {
    if (bytes[i] !== 0x4c || bytes[i + 1] !== 0x47) continue;
    const end = i + 5 + (bytes[i + 3] | (bytes[i + 4] << 8));
    if (end + 4 > bytes.length) continue;
    let crc = 0xffffffff;
    for (let k = i + 2; k < end; k++) {
      crc ^= bytes[k];
      for (let b = 0; b < 8; b++) crc = (crc >>> 1) ^ (crc & 1 ? 0xedb88320 : 0);
    }
    new DataView(bytes.buffer, bytes.byteOffset).setUint32(end, ~crc >>> 0, true);
    i = end + 3;
  }
}

test('an animation', async () => {
  const good = [picture(0xf800), encodeAnimation({ width: 9, height: 5, frameMs: 40, frames: [new Uint32Array(45).fill(0x80f800), new Uint32Array(45).fill(3)] })];
  await fuzz('an animation', 2500, (r, given) => {
    const bytes = given(r.oneIn(20) ? noise(r, 200) : damage(r, r.of(good)));
    const anim = orRefuses(() => decodeAnimation(bytes));
    if (!anim) return;
    if (anim.width * anim.height <= 65536) for (const what of ['frame', 'rgba']) orRefuses(() => anim[what](r.below(anim.frameCount + 1)));
    decodeAnimation(firstFrameFile(bytes));
  });
});

test('a GIF', async () => {
  const palette = [[0, 0, 0], [255, 0, 0], [0, 255, 0], [0, 0, 255]];
  const dots = (n) => Array.from({ length: n }, (_, i) => (i * 7 + (i >> 3)) % 4);
  const good = [
    makeGif({ width: 12, height: 10, palette, frames: [{ indices: dots(120), delay: 5 }, { indices: dots(20), left: 3, top: 2, w: 5, h: 4, transparent: 2, disposal: 2, delay: 1 }, { indices: dots(120), interlace: true, disposal: 3 }] }),
    makeGif({ width: 3, height: 3, palette, frames: [{ indices: dots(9) }], trailer: false }),
  ];
  await fuzz('a GIF', 1200, (r, given) => {
    const bytes = given(r.oneIn(25) ? noise(r, 200) : damage(r, r.of(good)));
    // Half of a huge canvas is right, and slow.
    if ((bytes[6] | (bytes[7] << 8)) * (bytes[8] | (bytes[9] << 8)) > 250000) return;
    const gif = orRefuses(() => decodeGif(bytes, { maxMs: 20000 }));
    if (!gif) return;
    for (const f of gif.frames) assert.ok(f.rgba.length === gif.width * gif.height * 4 && f.delayMs > 0);
    if (r.oneIn(150)) orRefuses(() => buildStartupAnimation(gif, { screen: { w: 64, h: 64, round: true }, maxBytes: 5000 }));
  });
});

test('a firmware file', async () => {
  const good = new Uint8Array(400);
  good[0] = 0xe9;
  good[12] = 9;
  good.set([0x32, 0x54, 0xcd, 0xab], 32);
  good.set(new TextEncoder().encode('#CANDASH-FW#app=dash;hw=s3;ver=1.0.0\0'), 200);
  assert.ok(checkFirmware(good, { chipId: 9, app: 'dash', hw: 's3' }).ok);
  await fuzz('a firmware file', 3000, (r, given) => {
    const res = checkFirmware(given(r.oneIn(20) ? noise(r, 300) : damage(r, good)), r.oneIn(3) ? undefined : { chipId: 9, app: 'dash', hw: 's3' });
    assert.ok(res.ok ? res.id.version : res.error);
    assert.ok([-1, 0, 1].includes(compareVersions(damageText(r, '1.0.0-rc1'), r.of(['1.0.0', '', null, '0.9']))));
  });
});

// ---- messages --------------------------------------------------------------------------------

test('release notes', async () => {
  const good = '<!-- x -->\r\n## What is **new**\n\n* a `b` by @c in https://github.com/a/b/pull/12\n1. one [two](https://x.y/z) <https://a.b>\n\n```\ncode\n```\n---\n_it_ *em* __st__ \\* a_b_c\n    more';
  const signs = ['*', '_', '**', '[', '](', '`', '<', '<!--', 'http://', '#', '\n', ' ', '~~~', '\\', 'a', '-', '1.'];
  await fuzz('release notes', 1500, (r, given) => {
    const text = given(r.oneIn(4) ? Array.from({ length: r.below(300) }, () => r.of(signs)).join('')
      : r.oneIn(20) ? r.of(signs).repeat(r.below(6000)) : damageText(r, good));
    const spans = [];
    for (const b of parseMarkdown(text)) spans.push(...(b.spans || []), ...(b.items || []).flat());
    for (const s of spans) {
      if (s.href !== undefined) assert.match(s.href, /^https?:\/\//i);
      if (!s.br) assert.equal(typeof s.text, 'string');
    }
  });
});

test('the settings, as another firmware may send them', async () => {
  await fuzz('display.json on the page', 1500, (r, given) => {
    const cfg = given(damageValue(r, settings()));
    const log = logOf(cfg);
    assert.ok(log.values.length <= 24 && log.rate >= 1);
    const pages = Array.isArray(cfg?.pages) ? cfg.pages : [];
    for (const rule of normalizePageRules(cfg?.pageRules, pages.length)) assert.ok(pages[rule.page] !== undefined);
    assert.ok(Number.isFinite(normalizeShiftLight(cfg?.shiftLight).rpm));
    assert.ok(Number.isFinite(normalizeColdEngine(cfg?.coldEngine).below));
    motionOf(cfg);
  });
});

test('a correction map of a log, with any settings', async () => {
  const e = logEncoder();
  e.head({ everyMs: 100, profile: '', values: ['rpm', 'tps', 'afr', 'afr_target', 'clt'].map((key) => ({ key, label: key, unit: key.startsWith('afr') ? 'AFR' : '', decimals: 1 })) });
  for (let i = 0; i < 60; i++) e.sample(100 * i, [i < 30 ? 2000 : 3000, 20, 14.7, 14, 90]);
  const log = readLog(Uint8Array.from([...logFileStart({ id: 1, kind: 'recorded', from: 0, to: 0 }), ...e.take()]));
  const good = { ...NEW_MAP, trim: 'tps', trimForm: 'percent100', targetAt: 14, low: 10, high: 18 };
  assert.ok(mapOfLog(log, mapOptions(NEW_MAP)).cells.some((c) => c.count));
  await fuzz('a correction map', 1500, (r, given) => {
    const o = mapOptions(given(damageValue(r, good)));
    assert.equal(typeof mapKey(o), 'string');
    const { cells } = mapOfLog(log, o);
    assert.equal(cells.length, o.across.points.length * o.up.points.length);
    assert.ok(cells.every((c) => Number.isFinite(c.sum) && Number.isFinite(c.correction)));
  });
});

test('live messages', async () => {
  const browser = installBrowser();
  const connection = new LiveConnection('ws://dash.test/ws', async () => 'key');
  try {
    connection.connect();
    const socket = FakeWebSocket.last;
    socket.open();
    let got = null;
    connection.on((msg) => { got = msg; });
    const good = { t: 'live', gen: 1, pg: 1, page: 0, pages: 2, can: { state: 'running', kbps: 500, data: true }, v: [900, 12.5, null] };
    await fuzz('live messages', 3000, (r, given) => {
      got = {};
      socket.message(given(r.oneIn(10) ? JSON.stringify(damageValue(r, [null, 5, 'x', [1]])[0] ?? null) : damageJson(r, good)));
      assert.ok(got && typeof got === 'object');
    });
  } finally {
    connection.pause();
    browser.uninstall();
  }
});

test('CAN frames, their identifiers and what someone types', async () => {
  const types = ['int', 'float32', 'float64', undefined, 'x'];
  await fuzz('CAN frames', 4000, (r, given) => {
    const sig = { start: r.between(-2, 70), len: r.between(-1, 70), order: r.of(['intel', 'motorola']), signed: r.oneIn(2), type: r.of(types), factor: r.of([1, 0.1, -5, 0, 1e300]), offset: r.of([0, -40, 1e308]) };
    const data = noise(r, 8);
    given(JSON.stringify([sig, [...data]]));
    const v = decodeSignal(data, r.oneIn(4) ? r.below(16) : data.length, sig);
    assert.ok(v === null || Number.isFinite(v));
    extractBits(data, data.length, sig);
    const id = parseCanId(damageText(r, r.of(['0x360', '360h', '864'])));
    assert.ok(Number.isNaN(id) || id >= 0);
    hexToBytes(damageText(r, 'D0 07 00'));
    assert.ok(!/^[=+\-@]/.test(safeCell(damageText(r, r.of(['\t=1+1', ' -5', '\u2028@x'])))));
  });
});
