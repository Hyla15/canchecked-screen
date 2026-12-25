// The values of a gauge with more than one: which suit a design, how they are kept, and what the
// preview draws of them (web/js/model/gauge_values.js, pages/gauge_svg.js).

import assert from 'node:assert/strict';
import { afterEach, beforeEach, test } from 'node:test';
import { installBrowser } from './fake_browser.mjs';
import { DESIGN_IDS, designValues, gaugeScale } from '../../web/js/model/gauge.js';
import { DESIGNS, DESIGN_PARTS, partColor } from '../../web/js/model/gauge_design.js';
import { filledParts, fitKey, fitParts, keysOf, normalizeParts, sampleParts } from '../../web/js/model/gauge_values.js';
import { itemSummary, normalizeItem } from '../../web/js/model/custom_layout.js';

let browser;
beforeEach(() => { browser = installBrowser(); });
afterEach(() => browser.uninstall());

const ALL = ['rpm', 'tps', 'map', 'clt', 'iat', 'afr', 'batt', 'oil_press', 'oil_temp', 'fuel_press', 'gear', 'speed'];

test('every design has a name and a colour for each of its values', () => {
  for (const id of DESIGN_IDS) assert.equal((DESIGN_PARTS[id] || [0]).length, designValues(id), id);
  assert.deepEqual(DESIGN_IDS.filter((id) => designValues(id) > 1), ['rings', 'halves', 'gear', 'trio', 'bars', 'quarters']);
});

test('the values that suit a design', () => {
  assert.equal(fitKey('zones', ALL), 'clt');
  assert.equal(fitKey('middle', ['rpm', 'lambda']), 'lambda');
  assert.equal(fitKey('middle', ['rpm']), 'rpm', 'nothing suits: what there is');
  assert.equal(fitKey('zones', []), '');
  const keys = (design, key, parts, offered = ALL) => fitParts(design, key, parts, offered).map((p) => p.key || '');
  assert.deepEqual(keys('gear', 'rpm'), ['', 'gear']);
  assert.deepEqual(keys('quarters', 'rpm'), ['', 'clt', 'oil_temp', 'iat', 'oil_press']);
  assert.deepEqual(keys('trio', 'oil_temp'), ['', 'batt', 'iat'], 'no value twice');
  assert.deepEqual(keys('trio', 'clt', undefined, ['clt', 'rpm']), ['', 'rpm', ''], 'too few values');
  assert.deepEqual(fitParts('swell', 'rpm', [{}, { key: 'clt' }], ALL), []);
  // From one design to the next, the ones that were chosen stay.
  assert.deepEqual(fitParts('halves', 'rpm', [{ label: 'Engine' }, { key: 'egt1', color: '#00FF00' }], ALL),
    [{ label: 'Engine' }, { key: 'egt1', color: '#00FF00' }, { key: 'oil_temp' }]);
  assert.deepEqual(keys('rings', 'rpm', [{}, { key: 'clt' }, { key: 'iat' }]), ['', 'clt']);
});

test('the parts of an item as the firmware writes them', () => {
  const look = { design: 'halves' };
  assert.deepEqual(normalizeParts([{ key: 'map', label: 'Engine', gaugeMax: 7000 }, { key: 'clt', color: '#85b7eb', gaugeMin: 'x' },
    { key: 'oil_temp', color: '#00ff00', label: '' }, { key: 'map' }], look),
  [{ label: 'Engine', gaugeMax: 7000 }, { key: 'clt' }, { key: 'oil_temp', color: '#00FF00' }]);
  assert.deepEqual(normalizeParts([{}, { key: '' }], look), []);
  assert.deepEqual(normalizeParts([{}, { key: 'clt' }], { design: 'ring' }), []);

  const item = normalizeItem({ type: 'value', key: 'rpm', x: 2, y: 2, w: 200, h: 200, style: 'both', look, parts: [{}, {}, { key: 'clt' }] });
  assert.deepEqual(item.parts, [{}, {}, { key: 'clt' }]);
  assert.deepEqual(keysOf(item), ['rpm', 'clt']);
  assert.deepEqual(filledParts(item).map((p) => [p.key, p.color]), [['rpm', '#FFFFFF'], ['', '#85B7EB'], ['clt', '#D85A30']]);
  assert.equal(itemSummary({ items: [item, { type: 'status' }] }), '2 values and the CAN status');
  assert.ok(!('parts' in normalizeItem({ ...item, look: { design: 'zones' } })));
});

test('a picture of a design to choose from has a value in every place, and never one twice', () => {
  const many = DESIGNS.map((d) => d.value).filter((id) => designValues(id) > 1);
  assert.equal(many.length, 6);
  for (const design of many) {
    for (const key of ['rpm', 'clt', 'iat', 'oil_temp', '5:X']) {
      const keys = sampleParts({ key, look: { design } }).map((p) => p.key);
      assert.equal(keys.length, designValues(design));
      assert.ok(keys.every(Boolean) && new Set(keys).size === keys.length, `${design} with ${key}: ${keys}`);
      assert.equal(keys[0], key);
    }
  }
  // What was chosen stays, also with its colour.
  const parts = [{}, { key: 'batt', color: '#112233' }];
  assert.deepEqual(sampleParts({ key: 'rpm', look: { design: 'halves' }, parts }).map((p) => p.key), ['rpm', 'batt', 'oil_temp']);
  assert.equal(sampleParts({ key: 'rpm', look: { design: 'halves' }, parts })[1].color, '#112233');
  assert.deepEqual(filledParts({ key: 'rpm', look: { design: 'halves' }, parts }).map((p) => p.key), ['rpm', 'batt', ''], 'on the page a place can be empty');
});

test('a gauge can have a scale of its own', () => {
  const cfg = { values: [{ key: 'clt', gaugeMin: 50, gaugeMax: 130 }] };
  assert.deepEqual(gaugeScale('clt', cfg, null, { gaugeMax: 110 }), { min: 50, max: 110 });
  assert.deepEqual(gaugeScale('clt', cfg, null, { gaugeMin: 140 }), { min: 40, max: 120 }, 'upside down: the default');
  assert.deepEqual(gaugeScale('clt', { ...cfg, units: { temperature: 'degF' } }, null, { gaugeMin: 60, gaugeMax: 100 }).max, 212);
});

test('the preview: an alert changes only the part of its own value', async () => {
  const { gaugeSvg } = await import('../../web/js/pages/gauge_svg.js');
  const value = (i, label, more = {}) => ({ scale: { min: 0, max: 100 }, zones: [], label, unit: '°C', decimals: 0, value: 40 + i, fill: partColor('halves', i), ...more });
  const draw = (...more) => gaugeSvg({ x: 0, y: 0, w: 200, h: 200 }, {
    style: 'both', look: { design: 'halves' }, theme: {}, scale: { min: 0, max: 1 }, values: ['RPM', 'Water', 'Oil'].map((l, i) => value(i, l, more[i])),
  });
  const texts = (g) => g.querySelectorAll('.plate-text').map((t) => t.textContent);
  const fills = (g) => g.querySelectorAll('path').map((p) => p.getAttribute('fill'));
  assert.deepEqual(texts(draw()), ['40 °C', 'RPM', '41°', 'Water', '42°', 'Oil']);
  const hot = draw({}, {}, { alert: { style: 'number', color: '#FF0000', text: 'HOT' } });
  assert.deepEqual(texts(hot), ['40 °C', 'RPM', '41°', 'Water', '42°', 'HOT']);
  assert.ok(fills(hot).includes('#FF0000') && fills(hot).includes('#85B7EB') && !fills(hot).includes('#D85A30'));
  const behind = draw({}, {}, { alert: { style: 'background', color: '#C00000' } });
  assert.equal(fills(behind).filter((f) => f === '#C00000').length, 1);
  assert.deepEqual(texts(draw({}, { fresh: false }, { used: false })), ['40 °C', 'RPM', '--°', 'Water']);
});
