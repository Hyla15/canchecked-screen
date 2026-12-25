// Writes test/fixtures/logs.json: log files as the web page writes them, byte for byte, with what is in them.
// The native tests (test/test_logs) have the dashboard's own encoder write the same, and test/js/log_file.test.mjs reads
// them. Run it again after a change to either side: node tools/log_trace.mjs

import { writeFileSync } from 'node:fs';
import { join } from 'node:path';

import { logEncoder, logFileStart } from '../web/js/model/log_file.js';
import { isMain, root } from './cli.mjs';

const hex = (bytes) => Buffer.from(bytes).toString('hex');

const RPM = { key: 'rpm', label: 'RPM', unit: 'rpm', decimals: 0 };
const AFR = { key: 'afr', label: 'AFR', unit: 'AFR', decimals: 2 };
const CLT = { key: 'clt', label: 'CLT', unit: '°C', decimals: 0 };
const LAT = { key: 'g_lat', label: 'G lateral', unit: 'g', decimals: 2 };

// Steps: { head }, { ms, values } (null: not there), { mark }, { gap }, { take: true } (what the dashboard does at every write).
const FILES = [
  {
    name: 'a drive with a mark, a value that goes missing and a gap',
    info: { id: 12, kind: 'automatic', from: 3000, to: 5200, firmware: '1.2.0' },
    steps: [
      { head: { everyMs: 100, profile: 'ME442', values: [RPM, AFR, CLT, LAT] } },
      ...Array.from({ length: 12 }, (_, i) => ({
        ms: 3000 + i * 100 + (i % 3), values: [850 + i * 37, i > 4 && i < 8 ? null : 14.7 - i * 0.13, 88, Math.fround(-0.4 + i * 0.07)],
      })),
      { mark: { ms: 3650, kind: 'alarm', text: 'CLT > 105 °C' } },
      { take: true },
      { gap: [4100, 4900] },
      { ms: 4900, values: [3000, 12.5, 90, 0] },
      { ms: 5000, values: [-1, -0.004, -40, -0.005] },
      { mark: { ms: 5000, kind: 'hand', text: '' } },
      { mark: { ms: 5100, kind: 'note', text: 'CAN errors: only listening' } },
      { ms: 5200, values: [null, null, null, null] },
    ],
  },
  {
    name: 'other values halfway, and numbers that need many bytes',
    info: { id: 4000000000, kind: 'saved', from: 0, to: 4294967295, firmware: '' },
    steps: [
      { head: { everyMs: 50, profile: 'My "ECU" <b>', values: Array.from({ length: 9 }, (_, i) => ({ key: `768:Sig${i}`, label: `Sig ${i}`, unit: '', decimals: i % 7 })) } },
      { ms: 4000000000, values: [0, 1.25, -2.5, 1e9, 3.4e38, 0.1, 0.000001, -1e-7, 65535] },
      { ms: 4000000049, values: [0, 1.25, -2.5, 1e9, 3.4e38, 0.1, 0.000001, -1e-7, 65535] },
      { ms: 4000000500, values: [1, 1.35, -2.4, -1e9, null, 0.2, 0.000002, 0, 0] },
      { head: { everyMs: 1000, profile: '', values: [RPM] } },
      { ms: 4000001000, values: [6999.5] },
      { ms: 4000002000, values: [7000.49] },
    ],
  },
];

export function encodeSteps(steps) {
  const e = logEncoder();
  const out = [];
  for (const s of steps) {
    if (s.head) e.head(s.head);
    else if (s.mark) e.mark(s.mark);
    else if (s.gap) e.gap(...s.gap);
    else if (s.take) out.push(...e.take());
    else e.sample(s.ms, s.values);
  }
  out.push(...e.take());
  return Uint8Array.from(out);
}

export function makeLogTrace() {
  return { files: FILES.map((f) => ({ ...f, start: hex(logFileStart(f.info)), blocks: hex(encodeSteps(f.steps)) })) };
}

if (isMain(import.meta.url)) {
  const path = join(root, 'test', 'fixtures', 'logs.json');
  writeFileSync(path, `${JSON.stringify(makeLogTrace(), null, 1)}\n`);
  console.log(`wrote ${path}`);
}
