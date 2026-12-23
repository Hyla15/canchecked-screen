// The analog gauges in the browser (web/js/model/gauge.js) follow the firmware's rules in
// lib/dashcore/src/dashcore/gauge.cpp: the same cases as test/test_gauge.

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import {
  STYLES, gaugeAngle, gaugeFraction, gaugeGeometry, gaugeMaxIntervals, gaugePoint, gaugeScale,
  gaugeTickLabels, gaugeTickText, gaugeTicks, gaugeZones, hasDial, normalizeStyle,
} from '../../web/js/model/gauge.js';
import { GAUGE_DEFAULTS } from '../../web/js/model/gauge_defaults.js';
import {
  commonAlign, commonStyle, sameConfig, setAllAligns, setAllStyles, setSlotAlign, setSlotStyle, setValueOverride, slotAlign,
  slotStyle, switchLayout, trimStyles,
} from '../../web/js/model/screen.js';
import { fromPreview, normalizeItem } from '../../web/js/model/custom_layout.js';
import { CHANNELS } from '../../web/js/profile/channels.js';
import { root } from '../../tools/cli.mjs';

const inside = (r, w, h) => r && r.w > 0 && r.h > 0 && r.x >= 0 && r.y >= 0 && r.x + r.w <= w && r.y + r.h <= h;

test('styles and their names', () => {
  assert.deepEqual(STYLES.map((s) => s.value), ['number', 'gauge', 'both']);
  assert.equal(normalizeStyle('dial'), 'number');
  assert.equal(normalizeStyle(undefined), 'number');
  assert.equal(normalizeStyle('both'), 'both');
  assert.ok(hasDial('gauge') && hasDial('both') && !hasDial('number'));
});

test('default scales match the firmware table and lie inside the plausible range', () => {
  const cpp = readFileSync(join(root, 'lib/dashcore/src/dashcore/gauge.cpp'), 'utf8');
  const ids = Object.fromEntries(CHANNELS.map((c) => [c.id, c]));
  const name = (id) => id.split('_').map((w) => w[0].toUpperCase() + w.slice(1)).join('');
  const rows = [...cpp.matchAll(/\{Channel::(\w+), (-?[\d.]+)f, (-?[\d.]+)f\}/g)];
  assert.equal(rows.length, Object.keys(GAUGE_DEFAULTS).length);
  for (const [id, [lo, hi]] of Object.entries(GAUGE_DEFAULTS)) {
    const row = rows.find((r) => r[1] === name(id)) || rows.find((r) => r[1].toLowerCase() === id.replace('_', ''));
    assert.ok(row, `${id} is in gauge.cpp`);
    assert.equal(Number(row[2]), lo, id);
    assert.equal(Number(row[3]), hi, id);
    assert.ok(lo >= ids[id].min && hi <= ids[id].max, `${id} inside its plausible range`);
  }
  assert.equal(GAUGE_DEFAULTS.protection_flags, undefined);
});

test('a value\'s scale: catalog default, overrides, and a crossed override ignored', () => {
  const catalog = { values: [{ key: 'rpm', gaugeMin: 0, gaugeMax: 8000 }, { key: '774:Knock', gaugeMin: 0, gaugeMax: 100 }] };
  assert.deepEqual(gaugeScale('rpm', { values: [] }, catalog), { min: 0, max: 8000 });
  assert.deepEqual(gaugeScale('rpm', { values: [{ key: 'rpm', gaugeMax: 9000 }] }, catalog), { min: 0, max: 9000 });
  assert.deepEqual(gaugeScale('rpm', { values: [{ key: 'rpm', gaugeMin: 1000, gaugeMax: 9000 }] }, catalog), { min: 1000, max: 9000 });
  assert.deepEqual(gaugeScale('rpm', { values: [{ key: 'rpm', gaugeMin: 8500 }] }, catalog), { min: 0, max: 8000 });
  assert.deepEqual(gaugeScale('clt', { values: [] }, null), { min: 40, max: 120 });  // no catalog yet: the table
  assert.deepEqual(gaugeScale('x1:Other', { values: [] }, catalog), { min: 0, max: 100 });
});

test('geometry: a whole round screen gets a centred 270° dial', () => {
  const g = gaugeGeometry(450, 450, 'both');
  assert.ok(g.valid);
  assert.deepEqual([g.start, g.sweep, g.r, g.cx, g.cy], [135, 270, 223, 225, 225]);
  assert.ok(inside(g.number, 450, 450) && inside(g.label, 450, 450));
  assert.ok(g.number.y > g.cy && g.label.y >= g.number.y + g.number.h);
  const only = gaugeGeometry(450, 450, 'gauge');
  assert.equal(only.number, null);
  assert.ok(inside(only.label, 450, 450));
  assert.equal(gaugeGeometry(40, 30, 'both').valid, false);
  assert.equal(gaugeGeometry(0, 0, 'gauge').valid, false);
});

test('geometry: a wide area gets a 180° dial unless the digits need the room', () => {
  const g = gaugeGeometry(400, 120, 'gauge');
  assert.deepEqual([g.start, g.sweep], [180, 180]);
  assert.ok(g.r > 80 && g.label.y > g.cy);
  const both = gaugeGeometry(400, 120, 'both');
  assert.equal(both.sweep, 270);
  assert.equal(both.r, 66);
  assert.ok(inside(both.number, 400, 120));
});

test('geometry: dial and text stay inside every size', () => {
  for (const style of ['gauge', 'both']) {
    for (let w = 40; w <= 480; w += 22) {
      for (let h = 30; h <= 480; h += 26) {
        const g = gaugeGeometry(w, h, style);
        if (!g.valid) continue;
        const at = `${w}x${h} ${style}`;
        assert.ok(g.cx - g.r >= 1.9 && g.cx + g.r <= w - 1.9, at);
        assert.ok(g.cy - g.r >= 1.9, at);
        if (g.sweep === 270) assert.ok(g.cy + 0.74 * g.r <= h - 1.9, at);
        assert.ok(inside(g.label, w, h), at);
        assert.ok(style === 'gauge' ? g.number === null : inside(g.number, w, h), at);
        assert.ok(g.label.y > g.cy, at);
      }
    }
  }
});

test('fraction, angle and points', () => {
  const rpm = { min: 0, max: 8000 };
  assert.equal(gaugeFraction(4000, rpm), 0.5);
  assert.equal(gaugeFraction(-300, rpm), 0);
  assert.equal(gaugeFraction(9100, rpm), 1);
  assert.equal(gaugeFraction(NaN, rpm), 0);
  assert.equal(gaugeFraction(5, { min: 3, max: 3 }), 0);
  const g = gaugeGeometry(450, 450, 'both');
  assert.equal(gaugeAngle(g, 0.5), 270);
  const p = gaugePoint(g, 270, 100);
  assert.ok(Math.abs(p.x - g.cx) < 0.01 && Math.abs(p.y - (g.cy - 100)) < 0.01);
});

test('ticks: round steps, as the firmware picks them', () => {
  let t = gaugeTicks({ min: 0, max: 8000 }, 8);
  assert.deepEqual([t.step, t.majors, t.minors, t.divisor], [1000, 9, 5, 1000]);
  assert.equal(gaugeTickText(t, 0), '0');
  assert.equal(gaugeTickText(t, 8000), '8');
  t = gaugeTicks({ min: Math.fround(0.7), max: Math.fround(1.3) }, 8);
  assert.ok(Math.abs(t.step - 0.1) < 1e-6);
  assert.deepEqual([t.majors, t.decimals], [7, 1]);
  assert.equal(gaugeTickText(t, t.first), '0.7');
  t = gaugeTicks({ min: 40, max: 120 }, 6);
  assert.deepEqual([t.step, t.majors, t.minors, t.divisor], [20, 5, 4, 1]);
  t = gaugeTicks({ min: 0, max: 150 }, 8);
  assert.deepEqual([t.step, t.majors], [25, 7]);
  t = gaugeTicks({ min: -10, max: 50 }, 8);
  assert.deepEqual([t.step, t.first], [10, -10]);
  assert.equal(gaugeTickText(t, -10), '-10');
  assert.equal(gaugeTickText(t, -1e-9), '0');
  t = gaugeTicks({ min: 0, max: 700 }, 6);
  assert.deepEqual([t.step, t.majors], [200, 4]);
  t = gaugeTicks({ min: 13, max: 87 }, 8);
  assert.deepEqual([t.step, t.first, t.majors], [10, 20, 7]);
  t = gaugeTicks({ min: 0, max: 1 }, 1);
  assert.deepEqual([t.majors, t.first, t.step], [2, 0, 1]);
  t = gaugeTicks({ min: 0, max: 0.001 }, 4);
  assert.deepEqual([t.majors, t.decimals], [5, 3], 'never more than three decimals');
  assert.equal(gaugeTicks({ min: 5, max: 5 }, 8).majors, 0);
  assert.equal(gaugeMaxIntervals(200), 10);
  assert.equal(gaugeMaxIntervals(30), 4);
  assert.ok(!gaugeTickLabels(40) && gaugeTickLabels(60));
});

test('zones from alert rules', () => {
  const z = gaugeZones([
    { when: 'above', limit: 105, color: '#FF0000' },
    { when: 'below', limit: 60, color: '#0000FF' },
    { when: 'bit', bit: 3, color: '#00FF00' },
    { when: 'above', limit: 200, color: '#FF0000' },
  ], { min: 40, max: 120 });
  assert.deepEqual(z, [{ from: 0.8125, to: 1, color: '#FF0000' }, { from: 0, to: 0.25, color: '#0000FF' }]);
  assert.deepEqual(gaugeZones(undefined, { min: 0, max: 1 }), []);
});

test('page styles: per slot, trimmed as the firmware writes them, kept per layout', () => {
  const page = { layout: 'big1small4', assign: 'auto', settings: {} };
  assert.equal(slotStyle(page, 3), 'number');
  setSlotStyle(page, 2, 'gauge');
  assert.deepEqual(page.styles, ['number', 'number', 'gauge']);
  setSlotStyle(page, 2, 'number');
  assert.equal(page.styles, undefined);  // all numbers: no "styles"
  setAllStyles(page, 'both', 5);
  assert.equal(commonStyle(page, 5), 'both');
  setSlotStyle(page, 4, 'number');
  assert.equal(commonStyle(page, 5), null);
  assert.deepEqual([0, 1, 2, 3, 4, 5].map((i) => slotStyle(page, i)), ['both', 'both', 'both', 'both', 'number', 'number']);
  assert.deepEqual(trimStyles(['gauge', 'number', 'x']), ['gauge']);
  assert.equal(trimStyles([]), null);

  switchLayout(page, 'grid6');
  assert.equal(page.styles, undefined);
  assert.deepEqual(page.saved.big1small4.styles, ['both', 'both', 'both', 'both']);
  setSlotStyle(page, 0, 'gauge');
  switchLayout(page, 'big1small4');
  assert.deepEqual(page.styles, ['both', 'both', 'both', 'both']);
  assert.deepEqual(page.saved.grid6, { assign: 'auto', settings: {}, styles: ['gauge'] });
  setAllStyles(page, 'number', 5);
  switchLayout(page, 'grid6');
  assert.deepEqual(page.saved.big1small4, { assign: 'auto', settings: {} });  // no empty "styles"
});

test('where the labels go: per slot, kept per layout, and only of the slots with a number', () => {
  const page = { layout: 'big1small4', assign: 'auto', settings: {} };
  assert.equal(slotAlign(page, 3), 'center');
  setSlotAlign(page, 1, 'left');
  setSlotAlign(page, 3, 'right');
  assert.deepEqual(page.labelAligns, ['center', 'left', 'center', 'right']);
  assert.equal(commonAlign(page, 5), null);
  assert.equal(commonAlign(page, 5, (i) => i === 1), 'left', 'the others show a gauge');
  assert.equal(commonAlign(page, 5, () => false), null);
  switchLayout(page, 'grid6');
  assert.equal(page.labelAligns, undefined);
  assert.deepEqual(page.saved.big1small4, { assign: 'auto', settings: {}, labelAligns: ['center', 'left', 'center', 'right'] });
  setAllAligns(page, 'right', 6);
  assert.equal(commonAlign(page, 6), 'right');
  switchLayout(page, 'big1small4');
  assert.deepEqual(page.labelAligns, ['center', 'left', 'center', 'right']);
  setAllAligns(page, 'center', 5);
  assert.equal(page.labelAligns, undefined, 'all in the middle: no "labelAligns"');
});

test('gauge scale overrides in the value list', () => {
  const cfg = { values: [{ key: 'rpm' }] };
  setValueOverride(cfg, 0, 'gaugeMax', '9000');
  setValueOverride(cfg, 0, 'gaugeMin', '0,5');
  assert.deepEqual(cfg.values[0], { key: 'rpm', gaugeMin: 0.5, gaugeMax: 9000 });
  setValueOverride(cfg, 0, 'gaugeMin', '');
  setValueOverride(cfg, 0, 'gaugeMax', 'abc');
  assert.deepEqual(cfg.values[0], { key: 'rpm' });
});

test('custom items keep a style only when it is not a number', () => {
  const base = { type: 'value', key: 'rpm', x: 0, y: 0, w: 100, h: 80 };
  assert.equal(normalizeItem(base).style, undefined);
  assert.equal(normalizeItem({ ...base, style: 'number' }).style, undefined);
  assert.equal(normalizeItem({ ...base, style: 'dial' }).style, undefined);
  assert.equal(normalizeItem({ ...base, style: 'both' }).style, 'both');
  assert.ok(sameConfig(normalizeItem({ ...base, style: 'gauge' }), normalizeItem(normalizeItem({ ...base, style: 'gauge' }))));
  // A layout made from the page's current one keeps its gauges.
  const c = fromPreview({ slots: [{ key: 'rpm', kind: 'big', style: 'both', rect: { x: 10, y: 10, w: 200, h: 200 } }] },
    { settings: {} }, { w: 466, h: 466, round: true });
  assert.equal(c.items[0].style, 'both');
});
