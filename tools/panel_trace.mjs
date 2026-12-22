// Writes test/fixtures/panels.json: the shapes and texts that the web page draws for the items of a page
// that are no gauge of a value: the G-meter (web/js/model/g_meter.js). The firmware's test
// (test/test_g_meter) compares lib/dashcore's results with it, and test/js/g_meter.test.mjs checks that it
// is up to date, so the previews and the screen draw the same.
//
//   node tools/panel_trace.mjs

import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { ballPlace, gMeterBall, gMeterDial, gMeterTexts } from '../web/js/model/g_meter.js';
import { gaugeGeometry } from '../web/js/model/gauge.js';
import { lookColors, normalizeLook } from '../web/js/model/gauge_design.js';
import { isMain, root } from './cli.mjs';
import { THEME, n3, shapeOut } from './gauge_trace.mjs';

const G_METERS = [
  { range: 1, trail: 3, flip: false, peaks: true },
  { range: 0.5, trail: 3, flip: true, peaks: true },
  { range: 1.5, trail: 0, flip: false, peaks: false },
];
// [to the right, forwards], in g.
const FORCES = [[0, 0], [0.3, 0], [0, -0.4], [-0.25, 0.2], [1.9, -1.2]];
const OWN_LOOK = { design: 'gmeter', colors: { face: '#081018', rim: 'none', fill: '#FFB000', label: '#30E0FF' }, opacity: { face: 60 } };

const textOut = (t) => ({ x: n3(t.x), baseline: n3(t.baseline), size: n3(t.size), room: n3(t.room), color: t.color });

export function gMeterCases() {
  const out = [];
  for (const [w, h] of [[462, 462], [200, 260], [80, 80]]) {
    for (const options of G_METERS) {
      const look = normalizeLook(out.length % 2 ? OWN_LOOK : { design: 'gmeter' });
      const g = gaugeGeometry(w, h, 'both', look);
      const c = lookColors(look, THEME);
      const way = FORCES.map(([right, forwards]) => ballPlace(options, right, forwards));
      out.push({
        w, h, look, options, forces: FORCES, way: way.map((p) => ({ x: n3(p.x), y: n3(p.y) })),
        texts: Object.fromEntries(Object.entries(gMeterTexts(g, options)).map(([k, t]) => [k, textOut(t)])),
        dial: gMeterDial(g, c, options).map(shapeOut), ball: gMeterBall(g, c, way).map(shapeOut),
      });
    }
  }
  return out;
}

export const buildPanelTrace = () => ({ theme: THEME, gMeters: gMeterCases() });

if (isMain(import.meta.url)) {
  const path = join(root, 'test/fixtures/panels.json');
  writeFileSync(path, `${JSON.stringify(buildPanelTrace())}\n`);
  console.log(`wrote ${path}`);
}
