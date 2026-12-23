// The gauge designs in the browser (web/js/model/gauge_design.js) follow the firmware
// (lib/dashcore/src/dashcore/gauge_design.cpp): the same defaults per design, the same names,
// and the recorded shapes in test/fixtures/gauge_designs.json are what the web draws today
// (test/test_gauge replays them on the firmware side).

import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { ARC_IDS, DESIGN_IDS, DESIGN_MIN_RADIUS, gaugeGeometry, hasPlate } from '../../web/js/model/gauge.js';
import {
  ARCS, COLOR_ROLES, DESIGNS, DESIGN_DEFAULTS, THICKNESS, dialShapes, lookColor, lookColors, normalizeLook, sameLook,
  peakShapes, segmentCount, segmentsLit, storedLook, valueShapes,
} from '../../web/js/model/gauge_design.js';
import { defaultRect, normalizeItem } from '../../web/js/model/custom_layout.js';
import { buildTrace } from '../../tools/gauge_trace.mjs';
import { root } from '../../tools/cli.mjs';

const cpp = readFileSync(join(root, 'lib/dashcore/src/dashcore/gauge_design.cpp'), 'utf8');
const lower = (s) => s.charAt(0).toLowerCase() + s.slice(1);

test('designs, arcs and thicknesses have the firmware\'s names', () => {
  assert.deepEqual(DESIGNS.map((d) => d.value), DESIGN_IDS);
  assert.deepEqual(DESIGN_IDS, [
    'classic', 'sport', 'ring', 'segments', 'vintage',
    'zones', 'peak', 'middle', 'picture', 'swell', 'rays', 'level', 'rolling', 'limit',
    'rings', 'halves', 'gear', 'trio', 'bars', 'quarters',
  ]);
  assert.deepEqual(DESIGN_IDS.filter(hasPlate), DESIGN_IDS.slice(5));
  for (const id of DESIGN_IDS.slice(1)) assert.match(cpp, new RegExp(`return "${id}";`));
  assert.deepEqual(ARCS.map((a) => a.value), ARC_IDS);
  for (const a of ARC_IDS.slice(1)) assert.match(cpp, new RegExp(`return "${a}";`));
  assert.deepEqual(THICKNESS.map((t) => t.value), ['thin', 'normal', 'thick']);
  const roles = cpp.match(/kRoleNames\[kLookRoles\] = \{([^}]*)\}/)[1].match(/"(\w+)"/g).map((s) => s.slice(1, -1));
  assert.deepEqual(COLOR_ROLES.map((r) => r.role), roles);
});

test('the default colours per design equal the firmware table', () => {
  const rows = [...cpp.matchAll(/\{GaugeDesign::(\w+), LookRole::(\w+), "([^"]+)"\}/g)];
  assert.ok(rows.length > 40);
  const fromCpp = {};
  for (const [, design, role, color] of rows) {
    const d = lower(design);
    fromCpp[d] = fromCpp[d] || {};
    fromCpp[d][lower(role)] = color.replace('@theme', '@');
  }
  for (const id of DESIGN_IDS) {
    assert.deepEqual(DESIGN_DEFAULTS[id].colors, fromCpp[id], `colours of ${id}`);
  }
  const ticks = Object.fromEntries([...cpp.matchAll(/\{GaugeDesign::(\w+), (true|false)\}/g)].map(([, d, on]) => [lower(d), on === 'true']));
  for (const id of DESIGN_IDS) assert.equal(DESIGN_DEFAULTS[id].minorTicks, ticks[id], `minor ticks of ${id}`);
  // Each design's smallest dial (the screen shows the number below it).
  assert.match(cpp, /Classic \|\| d == GaugeDesign::Ring \? 24\.0f : 32\.0f/);
  assert.match(cpp, /designHasPlate\(d\)\) return 36\.0f/);
  for (const id of DESIGN_IDS) assert.equal(DESIGN_MIN_RADIUS[id], hasPlate(id) ? 36 : (id === 'classic' || id === 'ring' ? 24 : 32), id);
});

test('each design reads well on black: its own colours are not black', () => {
  const black = { background: '#000000', value: '#FFFFFF', label: '#808080', unit: '#BDBDBD', bar: '#9C9C9C', needle: '#FF4A1C' };
  for (const id of DESIGN_IDS) {
    const c = lookColors({ design: id }, black);
    const face = c.face;
    for (const role of ['digits', 'numbers', 'label']) {
      const col = c[role];
      if (role === 'digits' && ['halves', 'gear', 'quarters'].includes(id)) { assert.equal(col, null, `${id}: a number has the colour of its value`); continue; }
      if (role === 'numbers' && hasPlate(id) && id !== 'rolling') { assert.equal(col, null, `${id} has no scale numbers`); continue; }
      assert.ok(col, `${id} ${role}`);
      const v = parseInt(col.slice(1), 16);
      const max = Math.max(v >> 16, (v >> 8) & 255, v & 255);
      // On its own face (Vintage's cream) dark is right; on black it must be light.
      if (!face || hasPlate(id)) assert.ok(max >= 0x80, `${id} ${role} ${col} is too dark on black`);
    }
  }
});

test('a look keeps only what differs from its design', () => {
  assert.equal(storedLook({ design: 'classic' }), null);
  assert.equal(storedLook(undefined), null);
  assert.deepEqual(storedLook({ design: 'sport' }), { design: 'sport' });
  assert.deepEqual(storedLook({ design: 'vintage', colors: { face: '#eee4cc', needle: '#112233' } }), { design: 'vintage', colors: { needle: '#112233' } });
  assert.deepEqual(storedLook({ design: 'ring', colors: { face: 'none' } }), { design: 'ring' });
  assert.deepEqual(storedLook({ design: 'sport', colors: { face: 'none' } }), { design: 'sport', colors: { face: 'none' } });
  assert.deepEqual(storedLook({ design: 'ring', needle: 'thick', band: 'thin', arc: 180 }), { design: 'ring', arc: '180', band: 'thin' });
  assert.deepEqual(storedLook({ design: 'segments', minorTicks: false, scaleNumbers: false }), { design: 'segments', scaleNumbers: false });
  assert.deepEqual(storedLook({ design: 'warp', colors: { rim: 'red', track: '#123456' } }), null);  // unknown: Classic
  assert.ok(sameLook({ design: 'sport', colors: { rim: '#E0262C' } }, { design: 'sport' }));
  // Classic follows the theme; an own colour does not.
  const theme = { needle: '#00FF00', label: '#808080' };
  assert.equal(lookColor({ design: 'classic' }, 'needle', theme), '#00FF00');
  assert.equal(lookColor({ design: 'classic', colors: { needle: '#0000ff' } }, 'needle', theme), '#0000FF');
  assert.equal(lookColor({ design: 'ring' }, 'face', theme), null);
  assert.equal(normalizeLook({ design: 'ring', colors: { face: 'none' } }).colors.face, undefined);
});

test('ring and segments light up to the value', () => {
  const theme = { background: '#000000', value: '#FFFFFF', label: '#808080', unit: '#BDBDBD', needle: '#FF4A1C' };
  for (const design of ['ring', 'segments']) {
    const look = { design };
    const g = gaugeGeometry(300, 300, 'both', look);
    const c = lookColors(look, theme);
    const zones = [{ from: 0.8, to: 1, color: '#FF2020' }];
    const empty = valueShapes(g, look, c, zones, 0);
    const half = valueShapes(g, look, c, zones, 0.5);
    const full = valueShapes(g, look, c, zones, 1);
    if (design === 'ring') {
      assert.equal(empty.filter((s) => s.k === 'arc').length, 0);
      const fill = half.find((s) => s.k === 'arc');
      assert.ok(Math.abs(fill.a1 - fill.a0 - g.sweep / 2) < 0.01);
      assert.deepEqual(fill.caps, [true, true]);
    } else {
      const n = segmentCount(g, look);
      assert.ok(n >= 12 && n <= 40, `${n} blocks`);
      assert.equal(half.filter((s) => s.k === 'arc').length, segmentsLit(0.5, n));
      assert.equal(full.filter((s) => s.k === 'arc').length, n);
      // The blocks in the alert zone take its colour.
      assert.equal(full.filter((s) => s.k === 'arc').at(-1).color, '#FF2020');
      assert.equal(dialShapes(g, look, c, { min: 0, max: 100 }, zones).filter((s) => s.block !== undefined).length, n);
    }
  }
});

test('the mark of a peak lies on the scale, and its colour is not the one behind it', () => {
  const theme = { background: '#000000', value: '#FFFFFF', label: '#808080', unit: '#BDBDBD', needle: '#FF4A1C' };
  for (const { value: design } of DESIGNS.filter((d) => !hasPlate(d.value))) {
    const look = { design };
    const g = gaugeGeometry(300, 300, 'both', look);
    const c = lookColors(look, theme);
    const [edge, mark] = peakShapes(g, look, c, 0.5);
    for (const [x, y] of [[mark.x0, mark.y0], [mark.x1, mark.y1]]) {
      assert.ok(Math.abs(x - g.cx) < 0.01 && y < g.cy - g.r * 0.5 && y >= g.cy - g.r, `${design}: halfway is straight up`);
    }
    assert.ok(edge.t0 > mark.t0 && edge.color === (c.face || '#000000'));
    for (const other of [edge.color, c.track, c.fill]) assert.notEqual(mark.color, other, design);
    // Off the scale: at its end.
    assert.deepEqual(peakShapes(g, look, c, 1.4), peakShapes(g, look, c, 1));
  }
});

test('a new gauge gets a square place; its look is kept with the item', () => {
  const c = { mode: 'easy', w: 466, h: 466, items: [] };
  const num = defaultRect(c, { type: 'value', key: 'rpm' });
  const dial = defaultRect(c, { type: 'value', key: 'rpm', style: 'both' });
  assert.ok(num.w > num.h);
  assert.equal(dial.w, dial.h);
  assert.deepEqual(normalizeItem({ type: 'value', key: 'rpm', style: 'gauge', look: { design: 'sport', colors: { rim: '#E0262C' } } }).look, { design: 'sport' });
  // An own look equal to Classic's defaults stays: the item does not follow the default look.
  assert.deepEqual(normalizeItem({ type: 'value', key: 'rpm', style: 'gauge', look: { design: 'classic' } }).look, { design: 'classic' });
  assert.equal(normalizeItem({ type: 'value', key: 'rpm', style: 'gauge' }).look, undefined);
});

test('the recorded shapes for the firmware test are up to date (node tools/gauge_trace.mjs)', () => {
  const stored = JSON.parse(readFileSync(join(root, 'test/fixtures/gauge_designs.json'), 'utf8'));
  assert.deepEqual(stored, JSON.parse(JSON.stringify(buildTrace())));
});
