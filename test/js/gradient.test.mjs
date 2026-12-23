// The colour that goes along with a value (web/js/model/gradient.js) and its editor
// (pages/gradient_editor.js). The dashboard does the same: test/test_gradient, with the same examples.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { afterEach, beforeEach, test } from 'node:test';
import { control, enter, hasText, installBrowser, press } from './fake_browser.mjs';
import { gradientColor, gradientTints, newGradient, normalizeGradient, withPoint } from '../../web/js/model/gradient.js';

const examples = JSON.parse(readFileSync(new URL('../fixtures/gradients.json', import.meta.url), 'utf8'));

let browser;
beforeEach(() => { browser = installBrowser(); });
afterEach(() => browser.uninstall());

test('the colours along a gradient', () => {
  for (const { gradient, colors } of examples.gradients) {
    for (const [value, color] of colors) assert.equal(gradientColor(gradient, value), color, `at ${value}`);
    assert.equal(gradientColor(gradient, NaN), null);
  }
  for (const g of examples.none) assert.equal(normalizeGradient(g), null);
});

test('as the firmware keeps it', () => {
  const p = (at, color) => ({ at, color });
  assert.deepEqual(normalizeGradient({ on: 'both', points: [p(90, '#ffffff'), p(40, '#378ADD'), p(110, '#E24B4A'), p(100, '#EF9F27'), p(120, '#000000')] }),
    { points: [p(40, '#378ADD'), p(90, '#FFFFFF'), p(100, '#EF9F27'), p(110, '#E24B4A')] });
  assert.deepEqual(gradientTints(null, 50), { number: null, meter: null });
  const [, meter, number] = examples.gradients.map((e) => e.gradient);
  assert.deepEqual(gradientTints(meter, 0), { number: null, meter: '#378ADD' });
  assert.deepEqual(gradientTints(number, 1), { number: '#FFFFFF', meter: null });
});

test('a new gradient, and one more point', () => {
  const g = newGradient({ min: 40, max: 120 });
  assert.deepEqual(g.points.map((p) => p.at), [60, 88, 110]);
  assert.deepEqual(normalizeGradient(newGradient({ min: -1, max: 1 })).points.length, 3);
  const more = withPoint(g);
  assert.deepEqual(more.points.map((p) => p.at), [60, 74, 88, 110]);
  assert.equal(more.points[1].color, gradientColor(g, 74), 'it changes nothing yet');
  assert.equal(withPoint(more).points.length, 4, 'no more than four');
});

test('the editor of a gradient', async () => {
  const { gradientEditor } = await import('../../web/js/pages/gradient_editor.js');
  const F = { scale: 5 / 9, offset: -160 / 9 };  // the points are kept in °C
  let now;
  const calls = [];
  let el;
  const draw = () => {
    el = gradientEditor({ gradient: now, unit: F, text: '°F', scale: { min: 40, max: 120 },
      onChange: (g, live) => { now = g; calls.push(!!live); if (!live) draw(); } });
  };
  draw();
  assert.equal(el.querySelectorAll('input').length, 1, 'only the switch');
  const toggle = el.querySelector('input');
  toggle.checked = true;
  toggle.fire('change');
  assert.equal(now.points.length, 3);
  assert.equal(control(el, 'Point 1: value').value, '140');

  enter(control(el, 'Point 1: value'), '104');
  assert.equal(now.points[0].at, 40);
  enter(control(el, 'Point 1: value'), '');
  assert.equal(now.points[0].at, 40);
  assert.equal(control(el, 'Point 1: value').value, '104', 'nothing typed: as it was');
  enter(control(el, 'Point 1: value'), String(now.points[1].at * 1.8 + 32));
  assert.equal(now.points.length, 3, 'no two points at one value');
  enter(control(el, 'Point 1: value'), '300');
  assert.deepEqual(now.points.map((p) => Math.round(p.at)), [88, 110, 149], 'in order again');

  calls.length = 0;
  const color = control(el, 'Point 2: colour');
  color.value = '#00ff00';
  color.fire('input');
  assert.deepEqual(calls, [true], 'while a colour is picked nothing is drawn again');
  assert.equal(now.points[1].color, '#00FF00');
  color.fire('change');
  assert.deepEqual(calls, [true, false]);

  press(el, 'Number');
  assert.equal(now.on, 'number');
  press(el, 'Both');
  assert.ok(!('on' in now));
  press(el, '+ Add point');
  assert.equal(now.points.length, 4);
  assert.ok(el.querySelectorAll('button').find((b) => b.textContent === '+ Add point').disabled);
  control(el, 'Remove point 1').click();
  control(el, 'Remove point 1').click();
  assert.equal(now.points.length, 2);
  assert.ok(control(el, 'Remove point 1').disabled);
  const off = el.querySelector('input');
  off.checked = false;
  off.fire('change');
  assert.equal(now, null);
  assert.ok(!hasText(el, 'button', '+ Add point'));
});

test('the preview of a gauge has the colours too', async () => {
  const { gaugeSvg } = await import('../../web/js/pages/gauge_svg.js');
  const draw = (design, more = {}) => gaugeSvg({ x: 0, y: 0, w: 200, h: 200 }, {
    style: 'both', look: { design }, theme: {}, scale: { min: 0, max: 100 }, zones: [], label: 'CLT', unit: '°C', decimals: 0, value: 70,
    tints: () => ({ number: '#12AB34', meter: '#AB3412' }), ...more,
  });
  const has = (g, color) => g.querySelectorAll('path, circle, line, rect, polygon, text, tspan').some((e) => [e.getAttribute('fill'), e.getAttribute('stroke'), e.style.cssText || ''].join(' ').includes(color));
  for (const design of ['classic', 'sport', 'ring', 'segments', 'vintage', 'zones', 'peak', 'middle', 'picture', 'swell', 'rays', 'level', 'rolling', 'limit']) {
    assert.ok(has(draw(design), '#12AB34') && has(draw(design), '#AB3412'), design);
    assert.ok(!has(draw(design, { tints: undefined }), '#12AB34'), design);
  }
  // White on the cream dial of Vintage: black, or nobody could see it.
  const vintage = draw('vintage', { tints: () => ({ number: '#FFFFFF', meter: '#FFFFFF' }) });
  assert.ok(vintage.querySelector('.gauge-digits').style.cssText.includes('fill:#000000'));
  const alert = draw('peak', { alert: { style: 'number', color: '#FF0000' } });
  assert.ok(has(alert, '#FF0000') && !has(alert, '#12AB34') && !has(alert, '#AB3412'));
});
