import { test } from 'node:test';
import assert from 'node:assert/strict';
import {
  REFRESH_MS, addPage, addValue, addableValues, canonical, clampRefresh, labelWithPeak, movePage, parseKey, refreshText,
  removePage, removeValue, sameConfig, setAuto, setSlot, setValueEnabled, setValueOverride, signalKey,
  slotLabel, switchLayout, unofferedLabel, valueDisplay,
} from '../../web/js/model/screen.js';
import { reconnectDelay } from '../../web/js/live.js';

const config = () => ({
  schema: 1,
  values: [{ key: 'rpm' }, { key: 'clt' }, { key: 'afr' }],
  pages: [{ layout: 'big1small4', assign: 'auto', settings: {} }],
  activePage: 0,
});

test('refresh levels match the firmware table', () => {
  // lib/dashcore/screen_config.cpp refreshIntervalMs()
  assert.deepEqual(REFRESH_MS, [2000, 1000, 700, 500, 300, 200, 150, 100, 70, 50, 0]);
  assert.equal(clampRefresh(12), 10);
  assert.equal(clampRefresh(-1), 0);
  assert.equal(clampRefresh('x'), 5);
  assert.match(refreshText(10), /Every frame/);
  assert.match(refreshText(5), /^5 times per second/);
  assert.match(refreshText(1), /^1 time per second/);
  assert.match(refreshText(0), /Every 2 seconds/);
});

test('switching layout keeps each layout\'s own setup', () => {
  const page = { layout: 'big1small4', assign: ['rpm', 'clt', '', '', ''], settings: { barMax: 8000 } };
  switchLayout(page, 'grid6');
  assert.equal(page.layout, 'grid6');
  assert.equal(page.assign, 'auto');
  assert.deepEqual(page.settings, {});
  assert.deepEqual(page.saved.big1small4, { assign: ['rpm', 'clt', '', '', ''], settings: { barMax: 8000 } });
  page.assign = ['afr', '', '', '', '', ''];
  switchLayout(page, 'big1small4');
  assert.deepEqual(page.assign, ['rpm', 'clt', '', '', '']);
  assert.deepEqual(page.settings, { barMax: 8000 });
  assert.deepEqual(Object.keys(page.saved), ['grid6']);  // the current layout is never in saved
  assert.deepEqual(page.saved.grid6.assign, ['afr', '', '', '', '', '']);
});

test('pages: add, move and remove keep the shown page', () => {
  const cfg = config();
  for (let i = 0; i < 7; i++) assert.ok(addPage(cfg, 'grid6'));
  assert.equal(addPage(cfg, 'grid6'), false, 'at most 8 pages');
  cfg.activePage = 2;
  movePage(cfg, 2, -1);
  assert.equal(cfg.activePage, 1);
  movePage(cfg, 0, 1);
  assert.equal(cfg.activePage, 0);
  assert.equal(movePage(cfg, 0, -1), false);
  removePage(cfg, 3);
  assert.equal(cfg.activePage, 0);
  cfg.activePage = 6;
  removePage(cfg, 6);
  assert.equal(cfg.activePage, 5, 'the last page removed: show the one before');
  const one = config();
  assert.equal(removePage(one, 0), false, 'never zero pages');
});

test('values: add, switch off, overrides', () => {
  const cfg = config();
  assert.equal(addValue(cfg, 'batt'), 3);
  setValueEnabled(cfg, 1, false);
  assert.equal(cfg.values[1].enabled, false);
  assert.equal(addValue(cfg, 'clt'), 1, 'adding a value that is there switches it on');
  assert.equal(cfg.values[1].enabled, undefined);
  setValueOverride(cfg, 0, 'label', '  Revs ');
  setValueOverride(cfg, 0, 'decimals', '9');
  assert.deepEqual(cfg.values[0], { key: 'rpm', label: 'Revs', decimals: 6 });
  setValueOverride(cfg, 0, 'label', '');
  setValueOverride(cfg, 0, 'decimals', '');
  assert.deepEqual(cfg.values[0], { key: 'rpm' });
  setValueOverride(cfg, 0, 'peak', 'max');
  assert.deepEqual(cfg.values[0], { key: 'rpm', peak: 'max' });
  assert.equal(labelWithPeak({ label: 'RPM', peak: 'max' }), 'RPM max');
  setValueOverride(cfg, 0, 'peak', '');
  assert.deepEqual(cfg.values[0], { key: 'rpm' });
  assert.equal(labelWithPeak({ label: 'RPM', peak: '' }), 'RPM');
  assert.ok(removeValue(cfg, 3));
  assert.equal(cfg.values.length, 3);
});

test('manual assignment starts from what the screen shows', () => {
  const page = { layout: 'big1small4', assign: 'auto', settings: {} };
  setAuto(page, false, ['rpm', 'clt', 'afr']);
  assert.deepEqual(page.assign, ['rpm', 'clt', 'afr']);
  setSlot(page, 4, 'batt', 5, []);
  assert.deepEqual(page.assign, ['rpm', 'clt', 'afr', '', 'batt']);
  const fresh = { layout: 'grid6', assign: 'auto', settings: {} };
  setSlot(fresh, 0, '', 3, ['rpm', 'clt', 'afr']);
  assert.deepEqual(fresh.assign, ['', 'clt', 'afr']);
  setAuto(fresh, true, []);
  assert.equal(fresh.assign, 'auto');
});

test('value keys and display', () => {
  assert.equal(signalKey(768, false, 'RPM'), '768:RPM');
  assert.equal(signalKey(419360254, true, 'X'), 'x419360254:X');
  assert.deepEqual(parseKey('x419360254:X'), { kind: 'signal', ext: true, msg: 419360254, name: 'X' });
  assert.deepEqual(parseKey('rpm'), { kind: 'channel', id: 'rpm' });
  const catalog = {
    values: [{ key: 'clt', label: 'CLT', unit: '°C', decimals: 0, available: true }],
    channels: [{ id: 'clt', label: 'CLT', unit: '°C', decimals: 0, mapped: true }, { id: 'egt1', label: 'EGT', unit: '°C', decimals: 0, mapped: false }],
  };
  const cfg = { values: [{ key: 'clt', label: 'Water', unit: '' }] };
  assert.deepEqual(valueDisplay('clt', cfg, catalog), { label: 'Water', unit: '', decimals: 0, available: true, off: false, peak: '' });
  assert.equal(unofferedLabel(valueDisplay('egt1', cfg, catalog)), 'EGT (not in the value list)');
  assert.equal(unofferedLabel(valueDisplay('clt', { values: [{ key: 'clt', enabled: false }] }, catalog)), 'CLT (off in the value list)');
  assert.equal(valueDisplay('egt1', cfg, catalog).available, false);
  assert.equal(valueDisplay('774:Knock', cfg, catalog).label, 'Knock');
  const signals = { messages: [{ id: 774, ext: false, name: 'ME1_7', signals: [{ name: 'Knock' }] }] };
  const add = addableValues(cfg, catalog, signals).map((a) => a.key);
  assert.deepEqual(add, ['egt1', 'g_lat', 'g_long', 'g_total', '774:Knock']);
});

test('config comparison ignores key order', () => {
  assert.ok(sameConfig({ a: 1, b: [1, { c: 2, d: 3 }] }, { b: [1, { d: 3, c: 2 }], a: 1 }));
  assert.ok(!sameConfig({ a: [1, 2] }, { a: [2, 1] }));
  assert.equal(canonical({ b: 1, a: 2 }), '{"a":2,"b":1}');
});

test('slot labels and reconnect delays', () => {
  assert.equal(slotLabel('big', 'big'), 'Main value');
  assert.equal(slotLabel('small3', 'value'), 'Small 3');
  assert.equal(slotLabel('cell12', 'value'), 'Cell 12');
  assert.equal(slotLabel('gauge', 'value'), 'Gauge');
  assert.deepEqual([0, 1, 2, 3, 10].map(reconnectDelay), [500, 1000, 2000, 4000, 4000]);
});

test('alerts per value', async () => {
  const { addAlert, removeAlert, setAlert, alertSummary, MAX_ALERTS } = await import('../../web/js/model/screen.js');
  const cfg = config();
  for (let i = 0; i < MAX_ALERTS; i++) assert.ok(addAlert(cfg, 1));
  assert.equal(addAlert(cfg, 1), false, 'at most 4 per value');
  assert.ok(setAlert(cfg, 1, 0, 'limit', '105,5'));
  assert.equal(cfg.values[1].alerts[0].limit, 105.5);
  assert.equal(setAlert(cfg, 1, 0, 'limit', ''), false, 'an empty limit keeps the old one');
  assert.equal(setAlert(cfg, 1, 0, 'limit', 'abc'), false);
  assert.ok(setAlert(cfg, 1, 1, 'when', 'below'));
  assert.ok(setAlert(cfg, 1, 1, 'style', 'flash'));
  assert.equal(setAlert(cfg, 1, 1, 'style', 'buzzer'), false);
  assert.ok(setAlert(cfg, 1, 1, 'color', '#00ff00'));
  assert.equal(cfg.values[1].alerts[1].color, '#00FF00');
  assert.equal(setAlert(cfg, 1, 1, 'color', 'green'), false);
  assert.equal(alertSummary(cfg.values[1].alerts.slice(0, 2)), 'above 105.5, below 0');
  for (let i = 0; i < MAX_ALERTS; i++) assert.ok(removeAlert(cfg, 1, 0));
  assert.equal(cfg.values[1].alerts, undefined, 'no empty list left in display.json');
});

test('the condition and duration of an alert', async () => {
  const { addAlert, alertSummary, conditionValues, setAlert, setAlertCondition } = await import('../../web/js/model/screen.js');
  const cfg = config();
  addAlert(cfg, 1);
  const a = cfg.values[1].alerts[0];
  assert.equal(setAlertCondition(cfg, 1, 0, 'limit', '5'), false, 'no condition yet');
  assert.ok(setAlertCondition(cfg, 1, 0, 'key', 'afr'));
  assert.deepEqual(a.if, { key: 'afr', when: 'above', limit: 0 });
  assert.ok(setAlertCondition(cfg, 1, 0, 'key', 'rpm'));
  assert.deepEqual(a.if, { key: 'rpm', when: 'above', limit: 500 }, 'with the engine running');
  assert.ok(setAlertCondition(cfg, 1, 0, 'limit', '1500,5'));
  assert.equal(setAlertCondition(cfg, 1, 0, 'limit', ''), false);
  assert.ok(setAlertCondition(cfg, 1, 0, 'when', 'below'));
  assert.equal(setAlertCondition(cfg, 1, 0, 'bit', 1), false);
  assert.equal(setAlertCondition(cfg, 1, 3, 'key', 'rpm'), false, 'no such alert');
  assert.deepEqual(a.if, { key: 'rpm', when: 'below', limit: 1500.5 });

  assert.ok(setAlert(cfg, 1, 0, 'forS', '1,5'));
  assert.equal(a.forMs, 1500);
  for (const bad of ['-1', '61', 'x']) assert.equal(setAlert(cfg, 1, 0, 'forS', bad), false, bad);
  assert.equal(a.forMs, 1500);
  assert.equal(alertSummary([a]), 'above 0 if rpm below 1500.5 for 1.5 s');
  assert.equal(alertSummary([{ when: 'bit', bit: 2, if: { key: 'rpm', when: 'above', limit: 500 } }], () => 'RPM'), 'bit 2 if RPM above 500');
  assert.ok(setAlert(cfg, 1, 0, 'forS', ''));
  assert.ok(setAlertCondition(cfg, 1, 0, 'key', ''));
  assert.deepEqual(a, { when: 'above', limit: 0, style: 'number', color: '#FF0000' }, 'as before, without either');

  const catalog = { values: [{ key: 'rpm', label: 'RPM' }, { key: 'clt', label: 'CLT' }, { key: 'gear', label: 'Gear' }], channels: [] };
  assert.deepEqual(conditionValues(cfg, catalog, 'clt').map((c) => c.label), ['RPM', 'Gear', 'afr'], 'not the value itself');
});

test('how long an alert shows, and on which pages', async () => {
  const { addAlert, alertSummary, setAlert } = await import('../../web/js/model/screen.js');
  const cfg = config();
  addAlert(cfg, 1);
  const a = cfg.values[1].alerts[0];
  const asBefore = { ...a };
  assert.equal(alertSummary([a]), 'above 0');
  assert.ok(setAlert(cfg, 1, 0, 'showS', '2,5'));
  assert.equal(a.showMs, 2500);
  for (const bad of ['', '0', '-1', '601', 'x']) assert.equal(setAlert(cfg, 1, 0, 'showS', bad), false, bad);
  assert.equal(a.showMs, 2500);
  assert.ok(setAlert(cfg, 1, 0, 'otherPages', false));
  assert.equal(a.otherPages, false);
  assert.equal(alertSummary([a, { when: 'below', limit: 5 }]), 'above 0 (at most 2.5 s, only on its own page), below 5');
  // It stays at least this long; not longer than it may show.
  assert.equal(setAlert(cfg, 1, 0, 'keepS', '60'), false);
  assert.ok(setAlert(cfg, 1, 0, 'showS', null));
  assert.ok(setAlert(cfg, 1, 0, 'keepS', '60'));
  assert.equal(a.keepMs, 60000);
  for (const bad of ['-1', '601', 'x']) assert.equal(setAlert(cfg, 1, 0, 'keepS', bad), false, bad);
  assert.equal(setAlert(cfg, 1, 0, 'showS', '59'), false);
  assert.ok(setAlert(cfg, 1, 0, 'showS', '90'));
  assert.equal(alertSummary([a]), 'above 0 (at least 60 s, at most 90 s, only on its own page)');
  assert.ok(setAlert(cfg, 1, 0, 'keepS', ''));
  assert.ok(setAlert(cfg, 1, 0, 'showS', null));
  assert.ok(setAlert(cfg, 1, 0, 'otherPages', true));
  assert.deepEqual(a, asBefore, 'the defaults are not written');
});

test('bit alerts, alert text and DBC bit names', async () => {
  const { addAlert, setAlert, alertSummary, bitNames, findSignalDef, truncateUtf8 } = await import('../../web/js/model/screen.js');
  const { readFileSync } = await import('node:fs');
  const cfg = config();
  addAlert(cfg, 0);
  assert.ok(setAlert(cfg, 0, 0, 'when', 'bit'));
  assert.deepEqual(cfg.values[0].alerts[0], { when: 'bit', bit: 0, style: 'number', color: '#FF0000' });
  assert.ok(setAlert(cfg, 0, 0, 'bit', '6'));
  assert.equal(setAlert(cfg, 0, 0, 'bit', '32'), false);
  assert.equal(setAlert(cfg, 0, 0, 'no such field', 1), false);
  assert.ok(setAlert(cfg, 0, 0, 'text', '  Overboost  '));
  assert.equal(alertSummary(cfg.values[0].alerts), 'Overboost (bit 6)');
  assert.ok(setAlert(cfg, 0, 0, 'when', 'above'));
  assert.equal(cfg.values[0].alerts[0].bit, undefined);
  assert.equal(cfg.values[0].alerts[0].limit, 0);
  assert.ok(setAlert(cfg, 0, 0, 'text', ''));
  assert.equal(cfg.values[0].alerts[0].text, undefined);
  assert.equal(truncateUtf8('Öltemperatur zu hoch!', 20), 'Öltemperatur zu hoc'); // Ö is 2 bytes
  assert.equal(new TextEncoder().encode(truncateUtf8('ééééééééééé', 20)).length, 20);

  // The ME442 profile: EPS_Ev_Msk lists its bits in the DBC comment (signals.json `bits`).
  const signals = JSON.parse(readFileSync(new URL('../../profiles/me442/signals.json', import.meta.url), 'utf8'));
  const def = findSignalDef(signals, { msg: 773, ext: false, signal: 'EPS_Ev_Msk' });
  assert.ok(def, 'EPS_Ev_Msk is in the profile');
  const names = bitNames(def);
  assert.equal(names[0], 'Oil Temperature');
  assert.equal(names[1], 'Oil Pressure');
  assert.equal(names[6], 'Overboost');
  assert.deepEqual(bitNames({ values: { 1: 'Fan', 4: 'Pump', 3: 'not a bit' }, bits: { 2: 'Pump 2', 40: 'too high' } }), { 0: 'Fan', 2: 'Pump 2' });
  assert.equal(findSignalDef(signals, { msg: 1, ext: false, signal: 'x' }), null);
});
