// Writes test/fixtures/shift_lights.json: where the web page (web/js/model/shift_light.js) puts
// the shift lights of every shape and style on a few screens, with their colour and the RPM they
// come on at. The firmware's test (test/test_shift_light) compares lib/dashcore's results with
// it, and test/js/shift_light.test.mjs checks that it is up to date.
//
//   node tools/shift_light_trace.mjs

import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { SHAPES, STYLES, shiftLamps, stepCount, stepRpm } from '../web/js/model/shift_light.js';
import { isMain, root } from './cli.mjs';

const RPM = 7300;
const SCREENS = [
  { w: 466, h: 466, round: true }, { w: 240, h: 240, round: true },
  { w: 480, h: 320, round: false }, { w: 320, h: 480, round: false },
];
const FIELDS = { disc: null, arc: ['cx', 'cy', 'inner', 'outer', 'from', 'to'], box: ['x', 'y', 'w', 'h'] };

const n4 = (v) => Math.round(v * 10000) / 10000;

// One line per light: [light, colour, RPM, kind, numbers]. A disc by the square around it.
function lampOut(l, steps) {
  const numbers = l.kind === 'disc'
    ? [l.x - l.r, l.y - l.r, 2 * l.r + 1, 2 * l.r + 1] : FIELDS[l.kind].map((f) => n4(l[f]));
  return [l.light, l.color, n4(stepRpm(RPM, l.step, steps)), l.kind, ...numbers];
}

export function shiftLightTrace() {
  const cases = [];
  for (const screen of SCREENS) {
    for (const shape of SHAPES) {
      for (const style of STYLES) {
        const cfg = { rpm: RPM, shape: shape.value, style: style.value };
        cases.push({ ...screen, ...cfg, lamps: shiftLamps(cfg, screen).map((l) => lampOut(l, stepCount(shape.count))) });
      }
    }
  }
  return { note: 'Written by tools/shift_light_trace.mjs', cases };
}

// Readable: a light per line.
export function traceText(trace) {
  const caseText = (c) => {
    const { lamps, ...head } = c;
    return `{${JSON.stringify(head).slice(1, -1)}, "lamps": [\n${lamps.map((l) => `  ${JSON.stringify(l)}`).join(',\n')}\n]}`;
  };
  return `{"note": ${JSON.stringify(trace.note)}, "cases": [\n${trace.cases.map(caseText).join(',\n')}\n]}\n`;
}

if (isMain(import.meta.url)) {
  const path = join(root, 'test/fixtures/shift_lights.json');
  const trace = shiftLightTrace();
  writeFileSync(path, traceText(trace));
  console.log(`${path}: ${trace.cases.length} cases`);
}
