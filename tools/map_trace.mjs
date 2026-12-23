// Writes test/fixtures/correction_map.json: what the web page's correction map (web/js/model/correction_map.js,
// map_panel.js) makes of a few drives, and where it draws what. The firmware's tests (test/test_correction_map)
// compare lib/dashcore's results with it, and test/js/correction_map.test.mjs checks that it is up to date, so
// the map on the screen and the one from a log are the same.
//
//   node tools/map_trace.mjs

import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { cellText, correctionMap, mapKey, mapOptions, mapWindow, pointPlace } from '../web/js/model/correction_map.js';
import { lookColors, normalizeLook } from '../web/js/model/gauge_design.js';
import { cellTone, mapColor, mapPanelPlace, pointText } from '../web/js/model/map_panel.js';
import { isMain, root } from './cli.mjs';
import { THEME, n3, shapeOut } from './gauge_trace.mjs';
import { graphDial } from '../web/js/model/graph.js';

const small = { across: { key: 'rpm', points: [1000, 2000, 3500, 5000] }, up: { key: 'map', points: [30, 50, 80, 100, 170.5] } };

// Drives of their own: the settings, the units, and how the values go. Numbers with a sine in them are
// rounded, so that they are the same everywhere.
const DRIVES = [
  { name: 'the standard settings', options: {}, units: { measured: 'afr', target: 'afr' }, everyMs: 33, seconds: 40 },
  { name: 'the target in lambda', options: { ...small, target: 'lambda_target' }, units: { measured: 'afr', target: 'lambda' }, everyMs: 50, seconds: 20 },
  { name: 'measured in lambda, target in AFR', options: { ...small, measured: 'lambda' }, units: { measured: 'lambda', target: 'afr' }, everyMs: 100, seconds: 20 },
  { name: 'a number for the target', options: { ...small, targetAt: 14.7, warm: false }, units: { measured: 'afr' }, everyMs: 100, seconds: 20 },
  { name: 'no target', options: { ...small, target: '' }, units: { measured: 'afr' }, everyMs: 100, seconds: 20 },
  { name: 'a trim around 0', options: { ...small, trim: '768:Lambda_Trim', trimForm: 'percent0' }, units: { measured: 'afr', target: 'afr' }, everyMs: 200, seconds: 20, trim: [-5, 10] },
  { name: 'a trim around 100', options: { ...small, trim: '768:Lambda_Trim', trimForm: 'percent100' }, units: { measured: 'afr', target: 'afr' }, everyMs: 200, seconds: 20, trim: [95, 10] },
  { name: 'a trim around 1', options: { ...small, trim: '768:Lambda_Trim', trimForm: 'factor' }, units: { measured: 'afr', target: 'afr' }, everyMs: 200, seconds: 20, trim: [0.95, 0.1] },
  { name: 'a trim that is off does not count', options: { ...small, trim: '768:Lambda_Trim' }, units: { measured: 'afr', target: 'afr' }, everyMs: 200, seconds: 20, trim: [95, 10] },
  { name: 'one reading a second', options: { ...small, stayMs: 0 }, units: { measured: 'afr', target: 'afr' }, everyMs: 1000, seconds: 60 },
  { name: 'units that do not go together', options: small, units: {}, everyMs: 100, seconds: 10, lambdaTarget: true },
];

const n2 = (v) => Number(v.toFixed(2));

function readings(d) {
  const out = [];
  for (let ms = 0; ms <= d.seconds * 1000; ms += d.everyMs) {
    const s = ms / 1000;
    const wave = (period, from = 0) => Math.sin((2 * Math.PI * (s + from)) / period);
    const lambda = d.options.measured === 'lambda';
    const cut = s % 9 > 8;  // the throttle closed: no fuel
    const afr = cut ? 20.5 : 14.2 + 0.9 * wave(3) + 0.4 * wave(0.7);
    const target = 14.7 - (s % 12 > 7 ? 2 : 0);
    const toLambda = d.lambdaTarget || d.options.target === 'lambda_target';
    const now = {
      across: s % 7 > 6.8 ? null : n2(3000 + 2600 * wave(23)),
      up: n2(d.options.up ? 80 + 70 * wave(17, 3) : 40 + 45 * wave(17, 3)),
      measured: s % 13 > 12.5 ? null : n2(lambda ? afr / 14.7 : afr),
      target: s % 11 > 10 ? null : n2(toLambda ? target / 14.7 : target),
      trim: d.trim ? n2(d.trim[0] + d.trim[1] * ((s % 5) / 5)) : null,
      warm: s < 1 ? null : n2(50 + 8 * s),
    };
    out.push([ms + (s > d.seconds / 2 ? 2500 : 0), ...['across', 'up', 'measured', 'target', 'trim', 'warm'].map((k) => now[k])]);
  }
  return out;
}

export function driveCases() {
  return DRIVES.map((d) => {
    const options = mapOptions(d.options);
    const map = correctionMap(options, d.units);
    const steps = readings(d);
    let counted = 0;
    for (const [ms, across, up, measured, target, trim, warm] of steps) counted += map.step({ across, up, measured, target, trim, warm }, ms) ? 1 : 0;
    const cells = map.cells.flatMap((c, i) => (c.count ? [[i, c.count, c.sum, c.corrected, c.correction,
      cellText(c, 'factor', 1), cellText(c, 'percent', 1), cellText(c, 'measured', 1)]] : []));
    return { name: d.name, options, key: mapKey(options), units: d.units, steps, counted, odd: map.oddCorrection, cells };
  });
}

export function placeCases() {
  const points = [500, 1000, 1500, 2500, 8000];
  return { points, values: [-100, 249, 250, 400, 500, 749.9, 750, 1000, 1250, 2000, 2499, 5000, 5250, 9000, 10750, 10751].map((v) => {
    const p = pointPlace(points, v);
    return [v, n3(p.at), p.within];
  }) };
}

// The dot goes to these cells, one after the other; where the window begins then.
const WAYS = [0, 1, 2, 3, 4, 5, 4, 5, 6, 5, 6, 9, 15, 14, 10, 9, 10, 9, -1, 3, 0];
export const windowCases = () => [[16, 2], [16, 4], [16, 6], [16, 10], [16, 16], [5, 6], [12, 8]].map(([points, cells]) => {
  const w = mapWindow(points, cells);
  return { points, cells, way: WAYS.map((c) => { const at = Math.min(points - 1, c); w.follow(at); return [at, w.from]; }) };
});

const LOOKS = [{ design: 'map' }, { design: 'map', colors: { face: '#081018', rim: 'none', low: '#7030FF', needle: '#202020' }, opacity: { face: 60 } }];
const textOut = (t) => (t ? { x: n3(t.x), baseline: n3(t.baseline), size: n3(t.size), room: n3(t.room) } : null);

export function panelCases() {
  const out = [];
  for (const [w, h, wide] of [[462, 462, false], [200, 260, false], [80, 80, false], [440, 300, true], [120, 200, true], [100, 80, true]]) {
    for (const [cells, numbers, bigNumber] of [[6, 'auto', true], [2, 'auto', false], [8, 'on', true], [16, 'auto', false], [10, 'off', true]]) {
      const look = normalizeLook(LOOKS[out.length % 2]);
      const c = lookColors(look, THEME);
      const p = mapPanelPlace(w, h, { wide, numbers, bigNumber }, Math.min(cells, 16), Math.min(cells, 12));
      out.push(p && {
        w, h, wide, cells, numbers, bigNumber, look, grid: p.grid, cellW: p.cellW, cellH: p.cellH, gap: p.gap, dot: n3(p.dot),
        cellSize: n3(p.cellSize), axisSize: n3(p.axisSize), everyColumn: p.everyColumn, everyRow: p.everyRow,
        number: textOut(p.number), label: textOut(p.label), dial: graphDial(p, c).map(shapeOut),
      });
    }
  }
  return out;
}

// [correction or null, readings, percent for all of the colour]
const TONES = [[1, 500, 10], [1.004, 50, 10], [1.05, 500, 10], [0.95, 12, 10], [1.3, 500, 10], [0.7, 5, 10], [1.02, 99, 5], [0.991, 100, 20]];
export const toneCases = () => LOOKS.map((l) => {
  const look = normalizeLook(l);
  const c = lookColors(look, THEME);
  return { look, tones: TONES.map(([factor, count, span]) => {
    const cell = { count, sum: 0, corrected: count, correction: Math.round(factor * 10000) * count };
    const tone = cellTone(cell, { shows: 'factor', span });
    return [factor, count, span, tone.off, tone.sure, mapColor(c, '#000000', tone)];
  }) };
});

const POINTS = [500, 8000, 6.7, 6.666, 0, -0.001, 100.4, 33.33, 1013.25, -40, 0.85, 2.5];
export const pointCases = () => POINTS.map((v) => [v, pointText(v)]);

export const buildMapTrace = () => ({
  theme: THEME, drives: driveCases(), places: placeCases(), windows: windowCases(), panels: panelCases(), tones: toneCases(), points: pointCases(),
});

if (isMain(import.meta.url)) {
  const path = join(root, 'test/fixtures/correction_map.json');
  writeFileSync(path, `${JSON.stringify(buildMapTrace())}\n`);
  console.log(`wrote ${path}`);
}
