// The pages that switch by themselves: display.json "pageRules" as the web page and the mock server keep it
// (web/js/model/page_rules.js), and which page is on the screen (tools/page_switcher.mjs). The firmware's
// test (test/test_page_rules) follows the same fixture.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';

import {
  LEAST_ON_PAGE_MS, MAX_PAGE_RULES, addPageRule, defaultLimit, normalizePageRules, pageRulesOf, ruleMargin, ruleScale, ruleText,
} from '../../web/js/model/page_rules.js';
import { removeDifference, rulesLookingAt, usedKeys } from '../../web/js/model/own_values.js';
import { movePage, removePage } from '../../web/js/model/screen.js';
import { TRACE_PATH, buildTrace, traceText } from '../../tools/page_rules_trace.mjs';
import { PageSwitcher } from '../../tools/page_switcher.mjs';

const rule = (page, more = {}) => ({ key: 'rpm', when: 'above', limit: 5000, page, ...more });

test('the fixture is up to date', () => {
  assert.equal(readFileSync(TRACE_PATH, 'utf8').replaceAll('\r\n', '\n'), traceText());
});

test('what a person sees: the steps at which the page changes', () => {
  const changes = Object.fromEntries(buildTrace().cases.map((c) => {
    let last = -1;
    return [c.name, c.steps.filter(([, , , now]) => { const is = now !== last; last = now; return is; }).map(([ms, , , now]) => [ms, now])];
  }));
  assert.deepEqual(changes['one rule around its limit'], [[1033, 0], [5033, -1], [8033, 0], [11033, -1]]);
  assert.deepEqual(changes['only when it lasts'], [[5000, 0], [9033, -1]]);
  assert.deepEqual(changes['two at once: the first one in the list counts'], [[2100, 1], [5100, 0], [9000, 1], [13000, 0], [17000, -1]]);
  assert.deepEqual(changes['someone chooses a page while two rules apply'], [[0, 0], [1000, -1], [8000, 0], [12000, -1], [17000, 1]]);
  assert.deepEqual(changes['the value is gone: back, and what was chosen still counts'], [[100, 0], [4000, -1], [9000, 0], [13000, -1], [25000, 0]]);
});

test('a value that hovers around the limit does not switch to and fro', () => {
  const s = new PageSwitcher();
  s.configure([rule(1)], [200], 0);
  let switched = 0;
  let before = -1;
  for (let ms = 0; ms < 120000; ms += 33) {
    const now = s.update([5000 + 150 * Math.sin(ms / 300)], ms);
    switched += now !== before;
    before = now;
  }
  assert.equal(switched, 1);
  // And one that goes far to and fro stays 3 seconds on each page.
  let last = null;
  for (let ms = 120000; ms < 240000; ms += 33) {
    const now = s.update([Math.floor(ms / 500) % 2 ? 6000 : 1000], ms);
    if (now === before) continue;
    if (last !== null) assert.ok(ms - last >= LEAST_ON_PAGE_MS);
    last = ms;
    before = now;
  }
  assert.ok(last !== null);
});

test('other settings: a rule that stays goes on where it was', () => {
  const s = new PageSwitcher();
  const [a, b] = [rule(1), rule(2, { key: 'clt', limit: 100 })];
  s.configure([a, b], [200, 2], 0);
  assert.equal(s.update([6000, 110], 0), 0);
  s.chosen(5000);
  s.configure([{ ...b, page: 3 }, a], [2, 200], 6000);  // moved, with another page
  assert.equal(s.update([110, 6000], 9000), -1, 'both wait until they have been over');
  s.configure([{ ...b, page: 3 }, { ...a, limit: 5500 }], [2, 200], 10000);
  assert.equal(s.update([110, 6000], 20000), 1, 'another limit is another rule');
  s.configure([{ ...b, page: 3 }], [2], 21000);
  assert.equal(s.showing, -1, 'gone, and its page with it');
});

test('display.json as the firmware reads it', () => {
  assert.deepEqual(normalizePageRules(undefined, 3), []);
  assert.deepEqual(normalizePageRules([rule(1), rule(2, { when: undefined, forMs: 1500.7 }), rule(0, { forMs: 1e9 })], 3),
    [rule(1), rule(2, { forMs: 1500 }), rule(0, { forMs: 60000 })]);
  for (const bad of [null, 5, {}, rule(3), rule(-1), rule(0.5), rule('1'), rule(1, { key: 'nothing' }), rule(1, { limit: '5' }), rule(1, { limit: 1e300 }), rule(1, { when: 'bit' })]) {
    assert.deepEqual(normalizePageRules([bad, rule(1)], 3), [rule(1)]);
  }
  assert.equal(normalizePageRules(new Array(12).fill(rule(1)), 3).length, MAX_PAGE_RULES);
});

test('pages that move or go take their rules along', () => {
  const cfg = () => ({ activePage: 0, pages: [{}, {}, {}, {}], pageRules: [rule(1), rule(3), rule(1, { limit: 6000 }), rule(0)] });
  const pagesAfter = (change) => { const c = cfg(); change(c); return pageRulesOf(c).map((r) => r.page); };
  assert.deepEqual(pagesAfter((c) => movePage(c, 1, -1)), [0, 3, 0, 1]);
  assert.deepEqual(pagesAfter((c) => movePage(c, 2, 1)), [1, 2, 1, 0]);
  assert.deepEqual(pagesAfter((c) => movePage(c, 0, -1)), [1, 3, 1, 0], 'it cannot');
  assert.deepEqual(pagesAfter((c) => removePage(c, 1)), [2, 0]);
  assert.deepEqual(pagesAfter((c) => removePage(c, 3)), [1, 1, 0]);
  const one = { activePage: 0, pages: [{}, {}], pageRules: [rule(1)] };
  removePage(one, 1);
  assert.equal('pageRules' in one, false, 'as if there never was one');
});

test('a difference that is removed takes its rules with it', () => {
  const cfg = {
    values: [{ key: 'diff1' }], pages: [{}, {}], differences: [{ id: 1, a: '768:Oil', b: 'clt' }],
    pageRules: [rule(1, { key: 'diff1' }), rule(1, { key: '768:Rail' }), rule(1, { key: 'diff1', limit: 3 })],
  };
  assert.deepEqual(usedKeys(cfg), ['diff1', '768:Rail', '768:Oil', 'clt']);
  assert.deepEqual(rulesLookingAt(cfg, 'diff1'), [1, 3]);
  removeDifference(cfg, 'diff1');
  assert.deepEqual(cfg.pageRules, [rule(1, { key: '768:Rail' })]);
  cfg.pageRules = [rule(1, { key: 'diff1' })];
  removeDifference(cfg, 'diff1');
  assert.equal('pageRules' in cfg, false);
});

test('the room around a limit', () => {
  const rpm = ruleScale('rpm', { values: [{ key: 'rpm', gaugeMax: 100 }] }, null);
  assert.deepEqual(rpm, { min: 0, max: 8000 }, 'not of a scale that someone chose');
  assert.equal(ruleMargin(rule(1), rpm), 200);
  assert.equal(ruleMargin(rule(1, { limit: 100 }), rpm), 50);
  assert.equal(ruleMargin(rule(1, { limit: -5 }), rpm), 0);
  assert.equal(ruleMargin(rule(1, { when: 'below', limit: 7900 }), rpm), 50);
  assert.ok(Math.abs(ruleMargin({ limit: 0.8 }, ruleScale('g_total', { units: {} }, null)) - 0.05) < 0.1);
});

test('a new rule: a high RPM, and a page that no rule shows yet', () => {
  const cat = { values: [{ key: 'clt', available: true }, { key: 'rpm', available: true }] };
  const cfg = { values: [], activePage: 1, pages: [{}, {}, {}] };
  for (let i = 0; i < 3; i++) assert.equal(addPageRule(cfg, cat), true);
  assert.deepEqual(cfg.pageRules.map((r) => [r.key, r.limit, r.page]), [['rpm', 6000, 0], ['rpm', 6000, 2], ['rpm', 6000, 0]]);
  for (let i = 0; i < 9; i++) addPageRule(cfg, cat);
  assert.equal(cfg.pageRules.length, 8);
  assert.equal(addPageRule({ values: [], pages: [{}] }, cat), false, 'nothing to switch to');
  assert.equal(defaultLimit({ min: -1, max: 1 }, 'below'), -0.5);
  assert.equal(ruleText(rule(1, { forMs: 1500 }), 'RPM', (n) => `${n} rpm`), 'RPM above 5000 rpm for 1.5 s: page 2');
});
