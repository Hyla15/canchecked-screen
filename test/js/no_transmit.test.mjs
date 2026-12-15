// A safety rule: the dashboard never sends frames of its own on the car's bus. It only
// receives (and acknowledges, in normal mode, as every node on a bus does). Only the bench
// simulator (src/sim/, a separate board) transmits.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readdirSync, readFileSync } from 'node:fs';
import { join, relative, sep } from 'node:path';
import { fileURLToPath } from 'node:url';

const root = fileURLToPath(new URL('../..', import.meta.url));
const TRANSMIT = /\btwai_(node_)?transmit\w*\s*\(/;

function sources(dir) {
  const out = [];
  for (const e of readdirSync(dir, { withFileTypes: true })) {
    const p = join(dir, e.name);
    if (e.isDirectory()) out.push(...sources(p));
    else if (/\.(c|cc|cpp|h|hpp)$/.test(e.name)) out.push(p);
  }
  return out;
}

test('no dashboard code transmits on the CAN bus', () => {
  const files = [...sources(join(root, 'src')), ...sources(join(root, 'lib'))]
    .filter((p) => !relative(root, p).split(sep).join('/').startsWith('src/sim/'));
  assert.ok(files.length > 20, 'the firmware sources were found');
  const found = files.filter((p) => TRANSMIT.test(readFileSync(p, 'utf8'))).map((p) => relative(root, p));
  assert.deepEqual(found, []);
});

test('the simulator is where frames are sent (the check above looks for the right call)', () => {
  const sim = sources(join(root, 'src', 'sim')).filter((p) => TRANSMIT.test(readFileSync(p, 'utf8')));
  assert.ok(sim.length >= 1);
});
