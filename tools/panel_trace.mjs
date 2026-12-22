// Writes test/fixtures/panels.json: the shapes and texts that the web page draws for the items of a page
// that are no gauge of a value: the G-meter (web/js/model/g_meter.js), the graphs (graph.js), and the texts,
// icons and pictures (item_art.js, boot_anim.js). The firmware's tests (test/test_g_meter, test/test_graph,
// test/test_item_art) compare lib/dashcore's results with it, and
// test/js/g_meter.test.mjs checks that it is up to date, so the previews and the screen draw the same.
//
//   node tools/panel_trace.mjs

import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { ballPlace, gMeterBall, gMeterDial, gMeterTexts } from '../web/js/model/g_meter.js';
import { gaugeGeometry } from '../web/js/model/gauge.js';
import { encodeAnimation, firstFrameFile } from '../web/js/model/boot_anim.js';
import { fitInside, shownText } from '../web/js/model/item_art.js';
import { graphDial, graphHelp, graphPlace, graphScale } from '../web/js/model/graph.js';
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

const GRAPH_LOOKS = [{ design: 'graph' }, { design: 'graph', band: 'thick', colors: { face: '#081018', rim: 'none', major: '#30E0FF' }, opacity: { face: 60 } }];

export function graphCases() {
  const out = [];
  for (const [w, h, wide] of [[462, 462, false], [200, 260, false], [80, 80, false], [440, 150, true], [120, 200, true], [90, 60, true]]) {
    for (const seconds of [10, 30, 60]) {
      const look = normalizeLook(GRAPH_LOOKS[out.length % 2]);
      const g = graphPlace(w, h, { seconds, wide }, look);
      const c = lookColors(look, THEME);
      out.push({
        w, h, wide, seconds, look, plot: g.plot, columns: g.columns, columnPx: g.columnPx, half: n3(g.half),
        number: textOut(g.number), label: textOut(g.label), dial: graphDial(g, c).map(shapeOut), help: graphHelp(g, c, 0.4).map(shapeOut),
      });
    }
  }
  return out;
}

// [lowest, highest, least height] and the scale around it.
const SCALES = [[12.1, 14.9, 1], [14.7, 14.7, 1], [0, 6500, 800], [-0.4, 0.35, 0.2], [88, 88.4, 8], [-40, -40, 8], [0, 0, 0], [99999, 100001, 0]];
export const scaleCases = () => SCALES.map(([low, high, least]) => {
  const s = graphScale(low, high, least);
  return { low, high, least, min: n3(s.min), max: n3(s.max) };
});

const TEXTS = ['OIL', 'Water 90°C', 'Café € 5', 'Привет', '100% ~ok~', '温度', '🏎 go', 'tab\there'];
export const textCases = () => TEXTS.map((text) => ({ text, shown: shownText(text) }));

const FITS = [[0, 0, 100, 50, 200, 200], [10, 20, 80, 80, 300, 100], [4, 4, 33, 90, 7, 5], [0, 0, 466, 466, 1, 400], [6, 8, 60, 40, 60, 40]];
export const fitCases = () => FITS.map(([x, y, w, h, pw, ph]) => ({ area: { x, y, w, h }, w: pw, h: ph, place: fitInside({ x, y, w, h }, pw, ph) }));

// A file of 3 x 2 pixels with a see-through one, one that is seen half, and the rest; and that of its first frame.
export function seeThroughCase() {
  const red = 0xf800;
  const half = 127 * 0x10000 + 0x07e0;
  const none = 255 * 0x10000;
  const file = encodeAnimation({ width: 3, height: 2, frameMs: 1000, frames: [[none, red, red, half, none, none], [red, red, red, red, red, red]] });
  return { file: [...file], first: [...firstFrameFile(file)] };
}

export const buildPanelTrace = () => ({ theme: THEME, gMeters: gMeterCases(), graphs: graphCases(), scales: scaleCases(), texts: textCases(), fits: fitCases(), seeThrough: seeThroughCase() });

if (isMain(import.meta.url)) {
  const path = join(root, 'test/fixtures/panels.json');
  writeFileSync(path, `${JSON.stringify(buildPanelTrace())}\n`);
  console.log(`wrote ${path}`);
}
