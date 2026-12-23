// Writes test/fixtures/gauge_designs.json: where the web page (web/js/model/gauge.js and
// gauge_design.js) puts the dials of every design, and the shapes it draws for them. The
// firmware's test (test/test_gauge) compares lib/dashcore's results with it, and
// test/js/gauge.test.mjs checks that it is up to date, so the previews and the screen draw
// the same dials.
//
//   node tools/gauge_trace.mjs

import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { ARC_IDS, DESIGN_IDS, designValues, gaugeGeometry, hasPlate } from '../web/js/model/gauge.js';
import { DESIGN_PARTS, dialShapes, lookColors, normalizeLook, partColor, peakShapes, valueShapes } from '../web/js/model/gauge_design.js';
import { plateTexts } from '../web/js/model/gauge_plate.js';
import { isMain, root } from './cli.mjs';

export const THEME = {
  background: '#101418', value: '#F0F0F0', label: '#8A8A8A', unit: '#C0C0C0', bar: '#9C9C9C', needle: '#FF4A1C',
};

const SIZES = [[466, 466], [300, 200], [200, 300], [160, 160], [120, 90], [80, 64], [400, 120], [240, 140]];

export const n3 = (v) => Math.round(v * 1000) / 1000;
const boxOut = (b) => (b ? [b.x, b.y, b.w, b.h] : null);

// One line per case: [w, h, style, design, arc, valid, cx, cy, r, start, sweep, half, bottom,
// number box or null, label box].
export function geometryCases() {
  const out = [];
  for (const [w, h] of SIZES) {
    for (const style of ['gauge', 'both']) {
      for (const design of DESIGN_IDS) {
        for (const arc of ARC_IDS) {
          const g = gaugeGeometry(w, h, style, { design, arc });
          out.push([w, h, style, design, arc, g.valid ? 1 : 0, n3(g.cx), n3(g.cy), g.r, g.start, g.sweep, g.half ? 1 : 0,
            n3(g.bottom), boxOut(g.number), boxOut(g.label)]);
        }
      }
    }
  }
  return out;
}

const ZONES = [{ from: 0, to: 0.15, color: '#2060FF' }, { from: 0.8, to: 1, color: '#FF2020' }];

// A look with its own colours and options, per design.
function ownLook(design) {
  const look = { design, arc: '240', minorTicks: design !== 'vintage', needle: 'thick', band: 'thin', colors: {} };
  look.colors.face = design === 'vintage' ? '#F2E8D0' : '#081018';
  if (design === 'ring' || design === 'segments') {
    look.colors.track = '#202830';
    look.colors.fill = '#FFB000';
  } else {
    look.colors.rim = '#C0C8D0';
    look.colors.needle = '#30E0FF';
    look.colors.hub = '#404040';
  }
  look.colors.numbers = '#E0E0E0';
  if (design === 'sport') look.scaleNumbers = false;
  return look;
}

export function shapeOut(s) {
  const o = { k: s.k };
  for (const f of ['x', 'y', 'r', 'x0', 'y0', 'x1', 'y1', 't0', 't1', 'w', 'h', 'r0', 'r1', 'r2', 'a0', 'a1', 'a', 'rIn', 'size']) {
    if (s[f] !== undefined) o[f] = n3(s[f]);
  }
  o.color = s.color ? s.color.toUpperCase() : null;
  if (s.text !== undefined) o.text = s.text;
  if (s.font) o.font = s.font;
  if (s.caps && s.caps[0]) o.cap0 = 1;
  if (s.caps && s.caps[1]) o.cap1 = 1;
  if (s.hole) o.hole = 1;
  if (s.block !== undefined) o.block = s.block;
  if (s.flat) o.flat = 1;
  if (s.cut) o.cut = 1;
  if (s.veil) o.veil = s.veil;
  return o;
}

export function shapeCases() {
  const out = [];
  for (const design of DESIGN_IDS.filter((id) => !hasPlate(id))) {
    for (const [w, h, style, scale] of [[300, 300, 'both', { min: 0, max: 8000 }], [220, 140, 'gauge', { min: 40, max: 120 }]]) {
      for (const own of [false, true]) {
        const look = own ? ownLook(design) : { design };
        const g = gaugeGeometry(w, h, style, look);
        const c = lookColors(look, THEME);
        out.push({
          w, h, style, scale, look: normalizeLook(look),
          dial: dialShapes(g, look, c, scale, ZONES).map(shapeOut),
          value: valueShapes(g, look, c, ZONES, 0.37, { background: THEME.background }).map(shapeOut),
          alert: valueShapes(g, look, c, ZONES, 0.93, { alert: '#FFD000', background: THEME.background }).map(shapeOut),
          stale: valueShapes(g, look, c, ZONES, null, { background: THEME.background }).map(shapeOut),
          peak: peakShapes(g, look, c, 0.7, { background: THEME.background }).map(shapeOut),
        });
      }
    }
  }
  return out;
}

// The designs on a plate: with the values as they can be, one after the other.
const PLATE_VALUES = [
  [{ fresh: true, fraction: 0.37 }],
  [{ fresh: true, fraction: 0.93, zones: ZONES, peak: 0.95 }],
  [{ fresh: true, fraction: 0.62, zones: ZONES, peak: 0.7, color: '#FFD000', low: 0.2, high: 0.9, middle: 0.7 }],
  [{ fresh: false, zones: ZONES, peak: 0.3, low: 0, high: 1, middle: 0.25 }],
];
// Limit also has the mark of an engine that is cold, with and without a value, and one past the scale.
const LIMIT_VALUES = [[{ fresh: true, fraction: 0.42, mark: 0.5 }], [{ fresh: false, mark: 0 }], [{ fresh: true, fraction: 0.9, peak: 0.95, mark: 1.2 }]];

// The same for a design with more than one: with their own colours, with alerts and peaks, one that is
// not chosen, and without data.
function partValues(design) {
  const all = (make) => Array.from({ length: designValues(design) }, (_, i) => make(i));
  return [
    all((i) => ({ fresh: true, fraction: [0.37, 0.93, 0.62, 0.08, 0.5][i], fill: partColor(design, i) })),
    all((i) => ({ fresh: true, fraction: [0.93, 0.1, 0.85, 0.5, 1][i], fill: partColor(design, i), zones: i % 2 ? [] : ZONES, peak: [0.95, 0.4, 0.9, -1, 1][i] })),
    all((i) => ({ fresh: true, fraction: 0.6, fill: '#C00000', zones: ZONES, peak: 0.7, patch: '#C00000', color: i === 1 ? '#FFD000' : null, used: i !== 2 })),
    all((i) => ({ fresh: i === 1, fraction: 0.3, fill: partColor(design, i), zones: ZONES, peak: 0.3 })),
  ];
}

// A look with everything different from the design's defaults.
function ownPlate(design) {
  const { colors } = normalizeLook({ design, colors: { face: '#081018', track: '#203040', fill: '#FFB000', needle: '#30E0FF', rim: 'none' } });
  return { design, arc: '240', minorTicks: design !== 'rolling', needle: 'thick', band: 'thin', colors, opacity: { face: 70, track: 30 } };
}

export function plateCases() {
  const out = [];
  for (const design of DESIGN_IDS.filter(hasPlate)) {
    for (const [w, h, style, scale] of [[300, 300, 'both', { min: 0, max: 8000 }], [180, 240, 'gauge', { min: 40, max: 120 }]]) {
      for (const look of [{ design }, ownPlate(design)]) {
        const g = gaugeGeometry(w, h, style, look);
        const c = lookColors(look, THEME);
        const n = normalizeLook(look);
        out.push({
          w, h, style, look: n,
          texts: plateTexts(g, n, style === 'both').map((t) => ({
            ...t, x: n3(t.x), baseline: n3(t.baseline), size: n3(t.size), room: n3(t.room),
          })),
          cases: (designValues(design) > 1 ? partValues(design) : design === 'limit' ? [...PLATE_VALUES, ...LIMIT_VALUES] : PLATE_VALUES).map((vs) => {
            const values = vs.map((v) => ({ scale, ...v }));
            return {
              values,
              dial: dialShapes(g, look, c, values).map(shapeOut),
              value: valueShapes(g, look, c, values, null, { background: THEME.background }).map(shapeOut),
            };
          }),
        });
      }
    }
  }
  return out;
}

export function buildTrace() {
  const parts = Object.fromEntries(Object.entries(DESIGN_PARTS).map(([design, all]) => [design, all.map(([, color]) => color)]));
  return { theme: THEME, zones: ZONES, parts, geometry: geometryCases(), shapes: shapeCases(), plates: plateCases() };
}

if (isMain(import.meta.url)) {
  const path = join(root, 'test/fixtures/gauge_designs.json');
  writeFileSync(path, `${JSON.stringify(buildTrace())}\n`);
  console.log(`wrote ${path}`);
}
