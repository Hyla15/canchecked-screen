// The Live tab's bus error line (web/js/model/bus_errors.js).

import assert from 'node:assert/strict';
import { test } from 'node:test';

import { busErrorPercent, busErrorsText, busModeText, busStateText } from '../../web/js/model/bus_errors.js';

test('errors per frame attempt', () => {
  assert.equal(busErrorPercent(0, 0), 0);
  assert.equal(busErrorPercent(4, 0), 100);
  assert.equal(busErrorPercent(1, 99), 1);
});

test('the state and the mode on the Live tab', () => {
  assert.equal(busStateText({}), '?');
  assert.equal(busStateText({ state: 'running' }), 'running');
  assert.match(busStateText({ state: 'failed' }), /did not start; trying again/);
  assert.match(busStateText({ state: 'errors' }), /too many bus errors: a bad contact/);
  assert.match(busModeText({ state: 'running', lo: false }), /^Normal/);
  assert.equal(busModeText({ state: 'listen-only', lo: true }), 'Listen only (never acknowledges)');
  assert.equal(busModeText({ state: 'errors', lo: true, wait: 28 }),
    'Listen only, so as not to disturb the ECU, until the bus is quiet (at least 28 s more)');
  assert.equal(busModeText({ state: 'errors', lo: true, wait: 0 }),
    'Listen only, so as not to disturb the ECU, until the bus is quiet');
  assert.equal(busModeText({ state: 'errors', lo: true, wait: 4, alone: true }),
    'Listen only, so as not to disturb the ECU, until the bus is quiet (at least 4 s more). Only the ECU and this dashboard are on the bus, so no new values come in until then');
});

test('the line on the Live tab', () => {
  assert.equal(busErrorsText({}), 'Not counted yet');
  assert.equal(busErrorsText(undefined), 'Not counted yet');
  assert.equal(busErrorsText({ err: 0, fpm: 24000, win: 60 }), 'None in the last minute');
  assert.equal(busErrorsText({ err: 0, fpm: 4000, win: 10 }), 'None in the last 10 s');
  assert.equal(busErrorsText({ err: 3, fpm: 24597, win: 60 }), '3 in the last minute (0.01 % of 24600 frames)');
  assert.equal(busErrorsText({ err: 1, fpm: 24599, win: 60 }), '1 in the last minute (under 0.01 % of 24600 frames)');
  assert.equal(busErrorsText({ err: 30, fpm: 0, win: 5 }), '30 in the last 5 s (100 % of 30 frames)');
});
