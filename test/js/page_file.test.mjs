// A page as a file (web/js/profile/page_file.js): what goes into it, what a file from someone else may
// not do, and what opening one changes: nothing but a new page.

import assert from 'node:assert/strict';
import { test } from 'node:test';

import { encodeAnimation } from '../../web/js/model/boot_anim.js';
import { clone, themeOf } from '../../web/js/model/screen.js';
import {
  MAX_PAGE_FILE_BYTES, emptyPlaces, makePageFile, openPage, pageKeys, planPage, readPageFile,
} from '../../web/js/profile/page_file.js';

const SCREEN = { w: 466, h: 466, round: true };
const LAYOUTS = ['grid6', 'quad4'];
const read = (doc) => readPageFile(typeof doc === 'string' ? doc : JSON.stringify(doc), { layouts: LAYOUTS, screen: SCREEN });
const picture = (color) => encodeAnimation({ width: 8, height: 8, frameMs: 100, frames: [new Uint16Array(64).fill(color)] });
const RED = picture(0xf800);
const BLUE = picture(0x001f);
const rect = { x: 100, y: 100, w: 120, h: 120 };

// Someone's dashboard, with everything that a page can use, and things that nobody else should get.
const mine = () => ({
  schema: 1, activePage: 0,
  wifi: { password: 'secret' }, startup: { animation: 'custom', seconds: 5 }, shiftLight: { enabled: true, rpm: 7000 },
  units: { temperature: 'degF' },
  theme: { background: '#101010', value: '#FFEE00', label: '#808080', unit: '#BDBDBD', bar: '#9C9C9C', needle: '#FF4A1C' },
  gaugeLook: { design: 'ring', colors: { fill: '#00FF00' } },
  values: [
    { key: 'rpm', label: 'Revs', gaugeMax: 7500, alerts: [{ when: 'above', limit: 7000, style: 'flash', color: '#FF0000', text: 'SHIFT' }] },
    { key: '768:Oil pump', label: 'Pump', unit: 'bar', decimals: 1, peak: 'min', gradient: { points: [{ at: 0, color: '#FF0000' }, { at: 5, color: '#00FF00' }] },
      alerts: [{ when: 'below', limit: 1.5, style: 'screen', color: '#FF0000', if: { key: 'diff3', when: 'above', limit: 5 }, forMs: 500 }] },
    { key: 'diff2', label: 'Over target' }, { key: 'diff3' }, { key: 'iat', label: 'Not on the page' },
  ],
  differences: [{ id: 2, a: 'afr', b: 'afr_target' }, { id: 3, a: 'oil_temp', b: 'clt' }, { id: 5, a: 'map', b: 'baro' }],
  pageRules: [{ key: 'rpm', when: 'above', limit: 5000, page: 1 }],
  pages: [
    {
      layout: 'custom', assign: 'auto', settings: {}, saved: { grid6: { assign: ['iat'] } },
      background: { type: 'picture', file: '4', darken: 30, animal: 'cat' },
      custom: { mode: 'free', w: 466, h: 466, items: [
        { type: 'value', key: 'rpm', ...rect, style: 'gauge' },
        { type: 'value', key: 'diff2', ...rect, style: 'both', look: { design: 'halves' }, parts: [{}, { key: 'clt' }, { key: '768:Oil pump', label: 'P' }] },
        { type: 'graph', key: 'oil_temp', helpKey: 'diff2', ...rect },
        { type: 'text', text: '<b>Hi</b>', ...rect }, { type: 'icon', icon: 'oil', ...rect },
        { type: 'picture', file: '7', ...rect }, { type: 'gmeter', ...rect }, { type: 'clock', ...rect },
      ] },
    },
    { layout: 'grid6', assign: 'auto', settings: { bigBar: true }, styles: ['gauge'], labelAligns: ['left'], background: { type: 'gif', file: '9' } },
  ],
});
const pictures = () => new Map([['4', RED], ['7', BLUE]]);
const made = (index = 0, more = {}) => makePageFile({ cfg: mine(), index, pictures: pictures(), screen: SCREEN, nameOf: (key) => `the ${key}`, ...more });

// Someone else's.
const theirs = () => ({
  schema: 1, activePage: 1,
  values: [{ key: 'rpm', label: 'RPM', alerts: [{ when: 'above', limit: 6000, style: 'number', color: '#00FF00' }] }, { key: 'clt' }, { key: 'diff1', label: 'Mine' }],
  differences: [{ id: 1, a: 'iat', b: 'clt' }],
  pageRules: [{ key: 'rpm', when: 'above', limit: 5000, page: 0 }],
  pages: [{ layout: 'grid6', assign: 'auto', settings: {} }, { layout: 'quad4', assign: ['rpm'], settings: {}, background: { type: 'picture', file: '1' } }],
});

test('a file has the page and what is on it, and nothing else', () => {
  const file = made();
  assert.deepEqual(Object.keys(file), ['format', 'schema', 'savedAt', 'screen', 'page', 'theme', 'gaugeLook', 'values', 'differences', 'names', 'pictures']);
  const text = JSON.stringify(file);
  for (const no of ['secret', 'wifi', 'startup', 'shiftLight', 'pageRules', 'units', 'saved"', 'Not on the page', 'baro', 'iat']) assert.ok(!text.includes(no), no);
  assert.deepEqual(file.values.map((v) => v.key), ['rpm', 'diff2', '768:Oil pump']);
  assert.deepEqual(file.values[0], mine().values[0]);
  assert.deepEqual(file.differences, mine().differences.slice(0, 2), 'also the one that only an alert looks at');
  assert.deepEqual(Object.keys(file.pictures), ['4', '7']);
  assert.deepEqual(file.theme, mine().theme);
  assert.deepEqual(file.gaugeLook, mine().gaugeLook);
  assert.equal(file.names['768:Oil pump'], 'the 768:Oil pump');
});

test('what is logged is of the dashboard, not of a page', () => {
  const cfg = { ...mine(), log: { auto: true, minutes: 30, rate: 20, maxMB: 8, touch: true, values: ['rpm'] } };
  const file = makePageFile({ cfg, index: 0, pictures: pictures(), screen: SCREEN });
  assert.ok(!('log' in file) && !JSON.stringify(file).includes('maxMB'));
  const mineToo = { ...mine(), log: { ...cfg.log, minutes: 5 } };
  openPage(mineToo, read(file));
  assert.equal(mineToo.log.minutes, 5, 'and opening one leaves it as it is');
});

test('a page with automatic values keeps those that it shows now, and a picture that is gone is left out', () => {
  const file = makePageFile({ cfg: mine(), index: 1, keys: ['rpm', '', 'clt'], screen: SCREEN });
  assert.deepEqual(file.page, { layout: 'grid6', assign: ['rpm', '', 'clt'], settings: { bigBar: true }, styles: ['gauge'], labelAligns: ['left'] });
  assert.deepEqual(file.pictures, {});
  assert.deepEqual(read(file).page, file.page);
  const without = made(0, { pictures: new Map([['7', BLUE]]) });
  assert.deepEqual(without.page.background, { animal: 'cat' });
  assert.equal(without.page.custom.items.length, 8);
  assert.equal(made(0, { pictures: new Map() }).page.custom.items.some((it) => it.type === 'picture'), false);
});

test('to another dashboard: a new page that looks the same, and the rest as it was', () => {
  const file = read(made());
  const cfg = theirs();
  const plan = planPage(file, cfg, (key) => key !== '768:Oil pump' && key !== 'afr_target');
  assert.equal(plan.full, false);
  assert.deepEqual(plan.values.map((v) => [v.key, v.known, v.listed, v.noRoom]),
    [['rpm', true, true, false], ['diff2', false, false, false], ['clt', true, true, false], ['768:Oil pump', false, false, false], ['oil_temp', true, false, false]]);
  assert.equal(plan.values[1].name, 'the diff2');
  assert.deepEqual(plan.alerts.map((a) => [a.id, a.listed, a.noRoom]), [['rpm#0', true, false], ['768:Oil pump#0', false, false]]);

  const index = openPage(cfg, file, { files: new Map([['4', '2'], ['7', '3']]) });
  assert.equal(index, 2);
  const before = theirs();
  for (const field of ['activePage', 'pageRules', 'schema']) assert.deepEqual(cfg[field], before[field]);
  assert.deepEqual(cfg.pages.slice(0, 2), before.pages);
  assert.deepEqual(cfg.values.slice(0, 3), before.values, 'also not the RPM, which the file has other settings for');
  assert.equal(cfg.theme, undefined);
  assert.equal(cfg.gaugeLook, undefined);

  const page = cfg.pages[2];
  assert.deepEqual(themeOf(cfg, page), mine().theme);
  assert.deepEqual(page.gaugeLook, mine().gaugeLook);
  assert.deepEqual(page.background, { type: 'picture', file: '2', darken: 30, animal: 'cat' });
  const items = page.custom.items;
  assert.equal(items.find((it) => it.type === 'picture').file, '3');
  // The difference has another number here, everywhere. The one that only an alert needs is not made.
  assert.deepEqual(cfg.differences, [...before.differences, { id: 2, a: 'afr', b: 'afr_target' }]);
  assert.equal(items[1].key, 'diff2');
  assert.equal(items[2].helpKey, 'diff2');
  assert.equal(items.find((it) => it.type === 'text').text, '<b>Hi</b>', 'text stays text');
  // New values come with their settings, without alerts, and automatic places leave them out.
  assert.deepEqual(cfg.values.slice(3), [
    { key: 'diff2', label: 'Over target', auto: false },
    { key: '768:Oil pump', label: 'Pump', unit: 'bar', decimals: 1, peak: 'min', gradient: mine().values[1].gradient, auto: false },
    { key: 'oil_temp', auto: false },
  ]);
});

test('differences: the same one is used, another one gets a free number, also in alerts and graphs', () => {
  const file = read(made());
  const cfg = { ...theirs(), values: [], differences: [{ id: 1, a: 'oil_temp', b: 'clt' }, { id: 2, a: 'iat', b: 'clt' }] };
  openPage(cfg, file, { alerts: ['768:Oil pump#0'] });
  assert.deepEqual(cfg.differences, [{ id: 1, a: 'oil_temp', b: 'clt' }, { id: 2, a: 'iat', b: 'clt' }, { id: 3, a: 'afr', b: 'afr_target' }]);
  const [, halves, graph] = cfg.pages[2].custom.items;
  assert.equal(halves.key, 'diff3');
  assert.equal(graph.helpKey, 'diff3');
  assert.equal(cfg.values.find((v) => v.key === '768:Oil pump').alerts[0].if.key, 'diff1');
  // B minus A is not the same as A minus B.
  const turned = { ...theirs(), differences: [{ id: 1, a: 'afr_target', b: 'afr' }] };
  openPage(turned, file);
  assert.equal(turned.differences.length, 2);
});

test('a correction map goes along with its settings, its values and nothing that was collected', () => {
  const cfg = mine();
  cfg.pages[0].custom.items = [{
    type: 'map', ...rect, up: { key: 'diff2', points: [-2, 0, 1, 5] }, measured: '768:Oil pump', target: 'afr_target', trim: 'diff3', shows: 'percent', cells: 4,
    collected: [1, 2, 3], look: { colors: { fill: '#00AA00' } },
  }];
  const file = read(makePageFile({ cfg, index: 0, pictures: pictures(), screen: SCREEN }));
  assert.deepEqual(pageKeys(file.page), ['rpm', 'diff2', '768:Oil pump', 'afr_target', 'diff3', 'clt']);
  assert.ok(!JSON.stringify(file).includes('collected'));
  const there = theirs();
  const plan = planPage(file, there, (key) => key !== '768:Oil pump');
  assert.deepEqual(plan.values.filter((v) => !v.known).map((v) => v.key), ['768:Oil pump']);
  openPage(there, file, { choices: { '768:Oil pump': 'afr', clt: '' } });
  const [map] = there.pages[2].custom.items;
  assert.deepEqual([map.across.key, map.up, map.measured, map.target, map.trim, map.warmKey, map.trimForm, map.shows, map.cells],
    ['rpm', { key: 'diff2', points: [-2, 0, 1, 5] }, 'afr', 'afr_target', 'diff3', '', 'off', 'percent', 4]);
  assert.deepEqual(there.differences.map((d) => [d.id, d.a]), [[1, 'iat'], [2, 'afr'], [3, 'oil_temp']]);
  assert.deepEqual(map.look, { colors: { fill: '#00AA00' } });
  // From someone else: what is no map becomes one, what is no value is refused.
  const broken = (change) => { const doc = makePageFile({ cfg, index: 0, pictures: pictures(), screen: SCREEN }); change(doc.page.custom.items[0]); return () => read(doc); };
  assert.equal(broken((it) => { it.across = [1]; it.up.points = [5, 4, 3, 2]; it.cells = {}; })().page.custom.items[0].cells, 6);
  assert.throws(broken((it) => { it.measured = '<img src=x>'; }), /damaged/);
  assert.throws(broken((it) => { it.up.key = 'diff7'; }), /damaged/);
});

test('all eight differences in use: said, and never the number of someone else', () => {
  const file = read(made());
  const cfg = { ...theirs(), differences: Array.from({ length: 8 }, (_, i) => ({ id: i + 1, a: `${700 + i}:A`, b: `${700 + i}:B` })) };
  const plan = planPage(file, cfg, () => true);
  assert.deepEqual(plan.values.filter((v) => v.noRoom).map((v) => v.key), ['diff2']);
  const other = clone(cfg);
  openPage(cfg, file, { alerts: ['768:Oil pump#0'] });
  assert.equal(cfg.differences.length, 8);
  assert.ok(!JSON.stringify(cfg.pages[2]).includes('diff'), 'its place is empty');
  assert.equal(cfg.values.find((v) => v.key === '768:Oil pump').alerts, undefined, 'without its condition it would be another alert');
  openPage(other, file, { choices: { diff2: 'afr' } });
  assert.equal(other.pages[2].custom.items[1].key, 'afr');
  assert.equal(other.pages[2].custom.items[2].helpKey, 'afr');
});

test('a value that the profile does not have: another one, an empty place, or "--"', () => {
  const file = read(made());
  const cfg = theirs();
  openPage(cfg, file, { choices: { '768:Oil pump': 'clt', oil_temp: '' }, alerts: ['768:Oil pump#0'] });
  const items = cfg.pages[2].custom.items;
  assert.deepEqual(items[1].parts.map((p) => p.key), [undefined, 'clt', 'clt']);
  assert.equal(items.some((it) => it.type === 'graph'), false);
  assert.ok(!cfg.values.some((v) => v.key === '768:Oil pump' || v.key === 'oil_temp'));
  assert.deepEqual(cfg.values.find((v) => v.key === 'clt'), { key: 'clt' }, 'the settings and the alerts are of the other value');
  const fixed = read(makePageFile({ cfg: mine(), index: 1, keys: ['rpm', '768:Oil pump', 'clt'], screen: SCREEN }));
  openPage(cfg, fixed, { choices: { '768:Oil pump': '' } });
  assert.deepEqual(cfg.pages[3].assign, ['rpm', '', 'clt']);
});

test('alerts only when they are asked for, after those that are there, and four at most', () => {
  const file = read(made());
  const cfg = theirs();
  openPage(cfg, file, { alerts: ['rpm#0'] });
  assert.deepEqual(cfg.values[0].alerts, [theirs().values[0].alerts[0], mine().values[0].alerts[0]]);
  openPage(cfg, file, { alerts: ['rpm#0'] });
  assert.equal(cfg.values[0].alerts.length, 2, 'not twice the same');
  cfg.values[0].alerts = Array.from({ length: 4 }, (_, i) => ({ when: 'above', limit: i, style: 'number' }));
  assert.equal(planPage(file, cfg, () => true).alerts[0].noRoom, true);
  openPage(cfg, file, { alerts: ['rpm#0'] });
  assert.equal(cfg.values[0].alerts.length, 4);
});

test('all eight pages in use: none is added, but in the place of the one that may go', () => {
  const file = read(made());
  const cfg = theirs();
  cfg.pages = Array.from({ length: 8 }, (_, i) => ({ layout: 'grid6', assign: [`rpm`, `${i + 1}:A`], settings: {} }));
  cfg.pageRules = [{ key: 'rpm', when: 'above', limit: 5000, page: 3 }, { key: 'rpm', when: 'above', limit: 6000, page: 5 }];
  assert.equal(planPage(file, cfg, () => true).full, true);
  const before = clone(cfg);
  assert.equal(openPage(cfg, file), -1);
  assert.deepEqual(cfg, before);
  assert.equal(openPage(cfg, file, { replace: 3 }), 7);
  assert.deepEqual(cfg.pages.slice(0, 7).map((p) => p.assign[1]), ['1:A', '2:A', '3:A', '5:A', '6:A', '7:A', '8:A']);
  assert.deepEqual(cfg.pageRules.map((r) => r.page), [4], 'the rule for the page that went is gone, the other follows its page');
});

test('the same colours and look as here are not kept twice', () => {
  const file = read(made());
  const cfg = { ...theirs(), theme: mine().theme, gaugeLook: mine().gaugeLook };
  openPage(cfg, file);
  assert.equal(cfg.pages[2].theme, undefined);
  assert.equal(cfg.pages[2].gaugeLook, undefined);
  // And a page that has its own takes them along again.
  const other = theirs();
  openPage(other, file);
  const again = makePageFile({ cfg: other, index: 2, screen: SCREEN });
  assert.deepEqual(again.theme, mine().theme);
  assert.deepEqual(again.gaugeLook, mine().gaugeLook);
});

test('a file that cannot be used says why', () => {
  const file = made();
  const text = JSON.stringify(file);
  const refused = (doc, why) => assert.throws(() => read(doc), why);
  refused(text.slice(0, -200), /not a page, or only a part of one/);
  refused('', /not a page/);
  for (const doc of ['null', '5', '[]', '{}', '{"format":"other"}']) refused(doc, /This is not a page of a dashboard/);
  refused({ format: 'canchecked-backup', schema: 1 }, /This is a backup/);
  refused({ format: 'canchecked-profile', schema: 1 }, /holds a profile/);
  refused({ ...file, schema: 2 }, /newer version\. Update the dashboard first/);
  refused({ ...file, schema: '1' }, /damaged/);
  refused({ ...file, page: null }, /damaged: it has no page/);
  refused({ ...file, page: { layout: 'custom' } }, /damaged/);
  refused({ ...file, page: { ...file.page, layout: 'hexagon' } }, /layout that this dashboard does not know/);
  refused({ ...file, differences: [] }, /damaged/);
  refused({ ...file, differences: [{ id: 2, a: 'afr', b: 'diff1' }] }, /damaged/);
  refused({ ...file, differences: [...file.differences, { id: 2, a: 'map', b: 'clt' }] }, /damaged/);
  refused({ ...file, pictures: { 4: file.pictures[4] } }, /damaged: one of its pictures/);
  const changed = clone(file);
  changed.pictures[7].data = `${changed.pictures[7].data.slice(0, 30)}AAAA${changed.pictures[7].data.slice(34)}`;
  refused(changed, /damaged: one of its pictures/);
  const items = (list) => ({ ...file, page: { layout: 'custom', custom: { ...file.page.custom, items: list } }, pictures: {} });
  refused(items([{ type: 'value', key: 'no such value', ...rect }]), /damaged/);
  assert.throws(() => read(' '.repeat(MAX_PAGE_FILE_BYTES + 1)), /too large/);
});

test('a field of another kind is a damaged file, never a raw error', () => {
  const file = made();
  const withField = (path, value) => {
    const doc = clone(file);
    const at = path.slice(0, -1).reduce((o, k) => o[k], doc);
    at[path.at(-1)] = value;
    return doc;
  };
  for (const [path, value] of [[['theme', 'background'], ['#FFFFFF']], [['page', 'custom', 'items', 0, 'w'], { toString: 1 }], [['values', 0, 'alerts', 0, 'color'], ['#FF0000']]]) {
    assert.throws(() => read(withField(path, value)), { name: 'Error', message: 'This file is damaged: something in it is not what it should be. Nothing was changed.' }, path.join('.'));
  }
  // Every field, as everything that JSON can hold: read, or refused with a sentence.
  const paths = (v, at = []) => (v && typeof v === 'object' ? Object.entries(v).flatMap(([k, x]) => [[...at, k], ...paths(x, [...at, k])]) : []);
  for (const path of paths(file)) {
    for (const value of [null, [], ['#FFFFFF'], {}, { toString: 1 }, 'x', '', -1, 1e308, true]) {
      try {
        const cfg = theirs();
        openPage(cfg, read(withField(path, value)), { alerts: ['rpm#0'] });
        for (const it of cfg.pages[2].custom.items) assert.ok([it.x, it.y, it.w, it.h].every(Number.isFinite), path.join('.'));
      } catch (e) {
        assert.ok(e.constructor === Error && /^This .*\.$/.test(e.message), `${path.join('.')} = ${JSON.stringify(value)}: ${e}`);
      }
    }
  }
});

test('what else is in a file does not come along', () => {
  const file = made();
  const odd = JSON.parse(JSON.stringify({ ...file, wifi: { ssid: 'x' }, extra: 1 }).replace('"schema":1', '"schema":1,"__proto__":{"polluted":1}'));
  odd.page.background.evil = 1;
  odd.page.custom.items[0].onclick = 'alert(1)';
  odd.page.settings = { constructor: 1, bigBar: 'x', ok: 2 };
  odd.values[0] = { ...odd.values[0], label: 'L'.repeat(500), enabled: false, auto: true, decimals: 99, showIn: 'miles', alerts: [{ style: 'none' }, { when: 'bit', bit: 99, style: 'number' }, 5, null, { limit: 5, style: 'number', color: 'red', text: 'x'.repeat(99), forMs: 1e12 }] };
  odd.theme = { background: 'url(x)', value: '#abcdef' };
  odd.gaugeLook = { design: 'halves' };
  odd.names = { rpm: '<img src=x onerror=alert(1)>' };
  const got = read(odd);
  assert.deepEqual(Object.keys(got), ['page', 'theme', 'gaugeLook', 'values', 'differences', 'names', 'pictures']);
  assert.equal({}.polluted, undefined);
  assert.equal(got.page.custom.items[0].onclick, undefined);
  assert.deepEqual(got.values[0], { key: 'rpm', label: 'L'.repeat(64), gaugeMax: 7500, alerts: [{ when: 'above', limit: 5, style: 'number', text: 'x'.repeat(20), forMs: 60000 }] });
  assert.equal(got.theme.background, '#000000');
  assert.equal(got.theme.value, '#ABCDEF');
  assert.deepEqual(got.gaugeLook, { design: 'classic' }, 'a design for more values is no default look');
  assert.equal(got.names.rpm, '<img src=x onerror=alert(1)>');
  const cfg = theirs();
  openPage(cfg, got);
  assert.ok(!JSON.stringify(cfg).includes('onclick') && !JSON.stringify(cfg).includes('evil'));
});

test('pictures go to places that are empty', () => {
  assert.deepEqual(emptyPlaces(2, new Set(['1', '3'])), ['2', '4']);
  assert.deepEqual(emptyPlaces(0, new Set()), []);
  const all = new Set(Array.from({ length: 31 }, (_, i) => String(i + 1)));
  assert.deepEqual(emptyPlaces(1, all), ['32']);
  assert.equal(emptyPlaces(2, all), null);
  assert.deepEqual(pageKeys({ layout: 'grid6', assign: ['rpm', '', 'rpm', 'clt'] }), ['rpm', 'clt']);
});
