// The steps of putting firmware on the dashboard (web/js/model/firmware_steps.js): where the bar is,
// and what a look at the dashboard after the restart says.

import assert from 'node:assert/strict';
import { test } from 'node:test';

import { EXPECTED_MS, afterRestart, barFraction, waitedPart } from '../../web/js/model/firmware_steps.js';

const near = (a, b) => assert.ok(Math.abs(a - b) < 1e-9, `${a} is not ${b}`);

test('one bar from the start to the end, for every way', () => {
  for (const way of ['file', 'online']) {
    near(barFraction(way, 'send', 0), 0);
    near(barFraction(way, 'send', 0.5), 0.35);
    near(barFraction(way, 'send', 1), 0.7);
    near(barFraction(way, 'restart', 0), 0.7);
    near(barFraction(way, 'restart', 1), 0.8);
    near(barFraction(way, 'trial', 0.5), 0.9);
    near(barFraction(way, 'done'), 1);
  }
  // Going back sends nothing: the restart and the trial have the whole bar.
  near(barFraction('back', 'restart', 0), 0);
  near(barFraction('back', 'restart', 1), 0.35);
  near(barFraction('back', 'trial', 1), 1);
  near(barFraction('back', 'done'), 1);
  // A part outside 0..1 stays in its step.
  near(barFraction('file', 'send', 1.5), 0.7);
  near(barFraction('file', 'restart', -1), 0.7);
});

test('a step that cannot be measured nears its end and does not get there', () => {
  assert.equal(waitedPart(0, EXPECTED_MS.restart), 0);
  assert.equal(waitedPart(-50, EXPECTED_MS.restart), 0);
  near(waitedPart(EXPECTED_MS.trial, EXPECTED_MS.trial), 1 - Math.exp(-1));
  assert.ok(waitedPart(1000, 5000) < waitedPart(2000, 5000));
  assert.equal(waitedPart(10 * 60 * 1000, EXPECTED_MS.trial), 0.95);
});

test('what a look after the restart says', () => {
  const before = { uptimeS: 300, sinceMs: 6000 };
  const look = (uptimeS, running, pendingVerify = false) => ({ update: { running, pendingVerify }, info: { device: { uptimeS } } });
  assert.equal(afterRestart(null, before, 'app1'), 'restart', 'no answer');
  // The firmware from before still answers: its uptime has gone on with the time.
  assert.equal(afterRestart(look(306, 'app0'), before, 'app1'), 'restart');
  // Whole seconds: 5 is as far as 306 may be rounded down.
  assert.equal(afterRestart(look(305, 'app0'), before, 'app1'), 'restart');
  assert.equal(afterRestart(look(4, 'app1', true), before, 'app1'), 'trial');
  assert.equal(afterRestart(look(12, 'app1'), before, 'app1'), 'done');
  assert.equal(afterRestart(look(4, 'app0'), before, 'app1'), 'back');
  assert.equal(afterRestart({ update: { running: 'app1' }, info: {} }, before, 'app1'), 'restart', 'no uptime: no conclusion');
  // A dashboard that had just started when it was asked.
  assert.equal(afterRestart(look(9, 'app0'), { uptimeS: 2, sinceMs: 7000 }, 'app1'), 'restart');
  assert.equal(afterRestart(look(3, 'app1'), { uptimeS: 2, sinceMs: 7000 }, 'app1'), 'done');
});
