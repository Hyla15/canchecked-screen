// Writes test/fixtures/gauge_designs.json: where the web page (web/js/model/gauge.js and
// gauge_design.js) puts the dials of every design, and the shapes it draws for them. The
// firmware's test (test/test_gauge) compares lib/dashcore's results with it, and
// test/js/gauge.test.mjs checks that it is up to date, so the previews and the screen draw
// the same dials.
//
//   node tools/gauge_trace.mjs

import { writeFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { ARC_IDS, DESIGN_IDS, gaugeGeometry } from '../web/js/model/gauge.js';
import { dialShapes, lookColors, normalizeLook, valueShapes } from '../web/js/model/gauge_design.js';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');

export const THEME = {
  background: '#101418', value: '#F0F0F0', label: '#8A8A8A', unit: '#C0C0C0', bar: '#9C9C9C', needle: '#FF4A1C',
};

const SIZES = [[466, 466], [300, 200], [200, 300], [160, 160], [120, 90], [80, 64], [400, 120], [240, 140]];

const n3 = (v) => Math.round(v * 1000) / 1000;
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

function shapeOut(s) {
  const o = { k: s.k };
  for (const f of ['x', 'y', 'r', 'x0', 'y0', 'x1', 'y1', 't0', 't1', 'w', 'h', 'r0', 'r1', 'a0', 'a1', 'a', 'rIn', 'size']) {
    if (s[f] !== undefined) o[f] = n3(s[f]);
  }
  o.color = s.color ? s.color.toUpperCase() : null;
  if (s.text !== undefined) o.text = s.text;
  if (s.font) o.font = s.font;
  if (s.caps && s.caps[0]) o.cap0 = 1;
  if (s.caps && s.caps[1]) o.cap1 = 1;
  if (s.hole) o.hole = 1;
  if (s.block !== undefined) o.block = s.block;
  return o;
}

export function shapeCases() {
  const out = [];
  for (const design of DESIGN_IDS) {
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
        });
      }
    }
  }
  return out;
}

export function buildTrace() {
  return { theme: THEME, zones: ZONES, geometry: geometryCases(), shapes: shapeCases() };
}

if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  const path = join(root, 'test/fixtures/gauge_designs.json');
  writeFileSync(path, `${JSON.stringify(buildTrace())}\n`);
  console.log(`wrote ${path}`);
}
