// Writes test/fixtures/shift_lights.json: where the web page (web/js/model/shift_light.js) puts
// the shift lights of every shape and style on a few screens, with their colour and the RPM they
// come on at. The firmware's test (test/test_shift_light) compares lib/dashcore's results with
// it, and test/js/shift_light.test.mjs checks that it is up to date. "cold" has engines that warm up and
// cool down (web/js/model/cold_engine.js), step by step.
//
//   node tools/shift_light_trace.mjs

import { writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { ColdEngine, coldShiftLight, normalizeColdEngine } from '../web/js/model/cold_engine.js';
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
  return { note: 'Written by tools/shift_light_trace.mjs', cases, cold: COLD.map(coldCase) };
}

// [ms, temperature or null]: one update after the other.
const COLD = [
  {
    name: 'warms up, hovers around the limit and cools down',
    cold: { enabled: true },
    usual: { enabled: true, rpm: 6500 },
    steps: [[0, 20], [500, 69.9], [1000, 70], [1500, 69.9], [2000, 70.1], [2999, 71], [3000, 71], [4000, 69], [9000, 65.1],
      [9500, 64.9], [10000, 65], [11000, 64.9], [11999, 60], [12000, 60], [13000, 66], [20000, 69.9], [21000, 70], [22000, 70]],
  },
  {
    name: 'the temperature is gone for a while, cold and warm',
    cold: { enabled: true, key: 'clt', below: 60, rpm: 3500, color: '#00A0FF' },
    usual: { enabled: true, rpm: 7000 },
    steps: [[0, null], [100, null], [200, 30], [300, null], [5000, 30], [5100, 61], [5600, null], [5700, 61], [6200, 61], [6700, 61],
      [7000, null], [8000, 58], [9500, 58], [10000, null], [11000, 40], [11900, 40], [12000, 40]],
  },
  { name: 'warm from the first temperature on', cold: { enabled: true }, usual: { enabled: true, rpm: 6500 }, steps: [[0, 70], [1000, 66], [3000, 66], [4000, 50], [5000, 50]] },
  { name: 'the usual lights are off', cold: { enabled: true, rpm: 4200 }, usual: { enabled: false, rpm: 3000 }, steps: [[0, 20], [1000, 90], [2000, 90]] },
  { name: 'the usual lights come earlier', cold: { enabled: true, rpm: 5000 }, usual: { enabled: true, rpm: 4500 }, steps: [[0, 20]] },
  { name: 'switched off', cold: { enabled: false }, usual: { enabled: true, rpm: 6500 }, steps: [[0, 20], [2000, 20]] },
  { name: 'without a value', cold: { enabled: true, key: '' }, usual: { enabled: true, rpm: 6500 }, steps: [[0, 20], [2000, 20]] },
];

// Per step: [ms, temperature, cold, the lights are on, the shift RPM].
function coldCase({ name, cold, usual, steps }) {
  const cfg = normalizeColdEngine(cold);
  const engine = new ColdEngine(cold);
  return {
    name, cold: cfg, usual,
    steps: steps.map(([ms, t]) => {
      const now = engine.update(t, ms);
      const lights = now ? coldShiftLight(usual, cfg) : usual;
      return [ms, t, now ? 1 : 0, lights.enabled ? 1 : 0, lights.rpm];
    }),
  };
}

// Readable: a light per line.
export function traceText(trace) {
  const caseText = (c) => {
    const { lamps, ...head } = c;
    return `{${JSON.stringify(head).slice(1, -1)}, "lamps": [\n${lamps.map((l) => `  ${JSON.stringify(l)}`).join(',\n')}\n]}`;
  };
  return `{"note": ${JSON.stringify(trace.note)}, "cases": [\n${trace.cases.map(caseText).join(',\n')}\n], "cold": [\n${trace.cold.map((c) => JSON.stringify(c)).join(',\n')}\n]}\n`;
}

if (isMain(import.meta.url)) {
  const path = join(root, 'test/fixtures/shift_lights.json');
  const trace = shiftLightTrace();
  writeFileSync(path, traceText(trace));
  console.log(`${path}: ${trace.cases.length} cases`);
}
