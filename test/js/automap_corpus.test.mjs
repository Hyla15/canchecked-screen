// The automatic mapping on DBC files as people have them (dbc_corpus.mjs). A wrong mapping is worse than none,
// so there is none; the other numbers may only get better. `node test/js/dbc_corpus.mjs --all` has all answers.

import { test } from 'node:test';
import assert from 'node:assert/strict';

import { CORPUS, mapFile, measure } from './dbc_corpus.mjs';

const measured = await measure();
const bad = (got) => measured.cases.flatMap((c) => c.rows.filter((r) => r.got === got).map((r) => `${c.name}: ${r.channel} ${r.detail}`));

test('no channel gets a wrong signal, and none that can be known is missed', () => {
  assert.deepEqual(bad('wrong'), []);
  assert.deepEqual(bad('not found'), []);
});

test('what can be known is not asked', () => {
  const needless = measured.cases.flatMap((c) => c.rows.filter((r) => r.needless).map((r) => `${c.name}: ${r.channel} ${r.detail}`));
  assert.deepEqual(needless, []);
  assert.ok(measured.total.right >= 364, `${measured.total.right} right`);
});

test('a file that cannot be used gets a message that says what is wrong', () => {
  const broken = measured.cases.filter((c) => c.broken);
  assert.ok(broken.length >= 8);
  assert.deepEqual(broken.filter((c) => !c.clear).map((c) => `${c.name}: ${c.message}`), []);
});

test('every doubt can be read by somebody who sees it for the first time', async () => {
  for (const c of CORPUS.filter((x) => x.unsure)) {
    const { auto } = await mapFile(c.bytes || new TextEncoder().encode(c.text), c.frames);
    for (const d of auto.doubts) {
      assert.match(d.why, /^[^a-z].*\.$/, c.name);
      assert.ok(d.why.length < 220, `${c.name}: ${d.why}`);
      assert.ok(d.candidates.length >= 1 && d.candidates.length <= 8);
      assert.ok(!auto.channels[d.channel], 'it stays without a signal');
      for (const x of d.candidates) {
        assert.ok(x.units === null || x.units.length, `${c.name}: ${x.signal} has a unit to choose`);
        assert.doesNotMatch(`${d.why} ${x.why}`, /undefined|null|NaN|Infinity/);
      }
    }
  }
});
