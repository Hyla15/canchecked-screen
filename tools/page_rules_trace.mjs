// Writes test/fixtures/page_rules.json: what the mock server's copy of the page rules (tools/page_switcher.mjs)
// does, step by step. test/test_page_rules replays it with the firmware's code, and test/js/page_rules.test.mjs
// checks that it is up to date and says what a person should see. Run it again after a change to either.
//
// Run: node tools/page_rules_trace.mjs

import { writeFileSync } from 'node:fs';
import { join } from 'node:path';

import { isMain, root } from './cli.mjs';
import { PageSwitcher } from './page_switcher.mjs';
import { ruleMargin } from '../web/js/model/page_rules.js';

export const TRACE_PATH = join(root, 'test', 'fixtures', 'page_rules.json');

const RPM = { min: 0, max: 8000 };    // a margin of 200
const TEMP = { min: 40, max: 120 };   // of 2
const G = { min: -1, max: 1 };        // of 0.05
const SPEED = { min: 0, max: 240 };   // of 6, less near the start
const revs = { key: 'rpm', when: 'above', limit: 5000, page: 1 };
const hot = { key: 'clt', when: 'above', limit: 105, forMs: 2000, page: 2 };
const cold = { key: 'oil_temp', when: 'below', limit: 60, page: 3 };

// A step: [ms, the value of each rule (null: none), what a person does first: "choose"].
const CASES = [
  {
    name: 'one rule around its limit', rules: [revs], scales: [RPM],
    steps: [[0, [900]], [1000, [4999]], [1033, [5000]], [1066, [4900]], [2000, [5100]], [4500, [4801]], [5000, [4800]], [5033, [4799]],
      [5066, [4999]], [5100, [5000]], [8000, [5000]], [8033, [5000]], [9000, [4000]], [11032, [4000]], [11033, [4000]]],
  },
  {
    name: 'over at once after the start, and a page stays for a while', rules: [revs], scales: [RPM],
    steps: [[0, [6000]], [33, [1000]], [2999, [1000]], [3000, [1000]], [3033, [6000]], [5999, [6000]], [6000, [6000]]],
  },
  {
    name: 'only when it lasts', rules: [hot], scales: [TEMP],
    steps: [[0, [90]], [1000, [106]], [2900, [106]], [2950, [102]], [3000, [106]], [4000, [103.5]], [4999, [106]], [5000, [106]], [9000, [103]], [9033, [102.9]]],
  },
  {
    name: 'two at once: the first one in the list counts', rules: [revs, hot], scales: [RPM, TEMP],
    steps: [[0, [900, 90]], [100, [900, 110]], [2100, [900, 110]], [2200, [6000, 110]], [5099, [6000, 110]], [5100, [6000, 110]], [9000, [900, 110]],
      [13000, [6000, 90]], [17000, [900, 90]], [20000, [900, 90]]],
  },
  {
    name: 'two rules with the same page', rules: [revs, { ...hot, forMs: 0, page: 1 }], scales: [RPM, TEMP],
    steps: [[0, [6000, 90]], [500, [900, 110]], [600, [900, 90]], [3000, [900, 90]]],
  },
  {
    name: 'someone chooses a page while two rules apply', rules: [revs, cold], scales: [RPM, TEMP],
    steps: [[0, [6000, 30]], [1000, [6000, 30], 'choose'], [5000, [6000, 30]], [6000, [4900, 30]], [7000, [4700, 30]], [8000, [6000, 30]],
      [12000, [900, 30]], [16000, [900, 63]], [17000, [900, 59]], [20000, [900, 59]]],
  },
  {
    name: 'chosen while a rule is not on for long enough yet', rules: [hot], scales: [TEMP],
    steps: [[0, [110]], [1500, [110], 'choose'], [9000, [110]], [10000, [90]], [11000, [110]], [13000, [110]]],
  },
  {
    name: 'a rule that begins after a page was chosen waits a moment', rules: [revs], scales: [RPM],
    steps: [[0, [900]], [10000, [900], 'choose'], [10100, [6000]], [12999, [6000]], [13000, [6000]]],
  },
  {
    name: 'the value is gone: back, and what was chosen still counts', rules: [revs], scales: [RPM],
    steps: [[0, [null]], [100, [6000]], [4000, [null]], [8000, [4900]], [9000, [5000]], [13000, [5000], 'choose'], [14000, [null]], [20000, [6000]],
      [24000, [4000]], [25000, [6000]]],
  },
  {
    name: 'G-forces, below zero', rules: [{ key: 'g_long', when: 'below', limit: -0.6, page: 1 }], scales: [G],
    steps: [[0, [0]], [100, [-0.7]], [4000, [-0.56]], [8000, [-0.54]], [12000, [-0.59]], [16000, [-0.6]]],
  },
  {
    name: 'limits near the ends of the scale can still be over',
    rules: [{ key: 'speed', when: 'above', limit: 5, page: 1 }, { key: 'speed', when: 'below', limit: 238, page: 2 }, { key: 'speed', when: 'above', limit: -3, page: 3 }],
    scales: [SPEED, SPEED, SPEED],
    steps: [[0, [0, 240, -4]], [100, [5, 240, -4]], [4000, [3, 240, -4]], [8000, [2, 240, -4]], [12000, [0, 238, -4]], [16000, [0, 239, -4]], [20000, [0, 239.5, -4]],
      [24000, [0, 240, -3]], [28000, [0, 240, -3.1]]],
  },
];

export function buildTrace() {
  return {
    note: 'Written by tools/page_rules_trace.mjs',
    cases: CASES.map(({ name, rules, scales, steps }) => {
      const switcher = new PageSwitcher();
      const margins = rules.map((r, i) => ruleMargin(r, scales[i]));
      switcher.configure(rules, margins, 0);
      return {
        name, rules, scales: scales.map((s) => [s.min, s.max]), margins,
        steps: steps.map(([ms, readings, act]) => {
          if (act) switcher.chosen(ms);
          return [ms, readings, act ? 1 : 0, switcher.update(readings, ms)];
        }),
      };
    }),
  };
}

export function traceText(trace = buildTrace()) {
  return `{"note": ${JSON.stringify(trace.note)}, "cases": [\n${trace.cases.map((c) => JSON.stringify(c)).join(',\n')}\n]}\n`;
}

if (isMain(import.meta.url)) {
  writeFileSync(TRACE_PATH, traceText());
  console.log(`wrote ${TRACE_PATH}`);
}
