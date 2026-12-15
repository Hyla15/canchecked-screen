import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { decodeSignal, hexToBytes } from '../../web/js/dbc/decode.js';
import { CAN_BITRATES, buildMapping, findSignal } from '../../web/js/profile/build.js';
import { root } from '../../tools/cli.mjs';
import { renderProfile, renderSeedList, existingTimes, SEEDS_FILE } from '../../tools/make_profile.mjs';
import { SEEDS } from '../../tools/profiles/index.mjs';
import { parseDbc, decodeDbcBytes, toSignalsLayer } from '../../web/js/dbc/parser.js';
import { autoMap } from '../../web/js/profile/automap.js';

const vectors = JSON.parse(readFileSync(join(root, 'test/fixtures/decode_vectors.json'), 'utf8'));
const readJson = (rel) => JSON.parse(readFileSync(join(root, rel), 'utf8'));
const close = (actual, expected, what) =>
  assert.ok(Math.abs(actual - expected) <= 1e-9 * Math.max(1, Math.abs(expected)), `${what}: ${actual} != ${expected}`);

test('the CAN bitrates are those of the firmware', () => {
  const header = readFileSync(join(root, 'lib/dashcore/src/dashcore/profile.h'), 'utf8');
  const list = header.match(/kCanBitrates\[\] = \{([^}]*)\}/)[1].split(',').map((s) => Number(s.trim()));
  assert.deepEqual(CAN_BITRATES, list);
});

test('shared signal vectors (JS decoder)', () => {
  for (const v of vectors.signals) {
    const got = decodeSignal(hexToBytes(v.data), v.dlc, v.sig);
    if (v.expect === null) assert.equal(got, null, v.name);
    else close(got, v.expect, v.name);
  }
});

// Decodes a frame through the profile's mapping, as the device does.
function decodeThroughMapping(signals, mapping, frame) {
  const out = {};
  const data = hexToBytes(frame.data);
  for (const [ch, ref] of Object.entries(mapping.channels)) {
    if (ref.msg !== frame.id || ref.ext !== frame.ext) continue;
    const { sig } = findSignal(signals, ref);
    const v = decodeSignal(data, data.length, sig);
    if (v !== null) out[ch] = v;
  }
  return out;
}

test('shared ME442 frame vectors (JS, committed profile)', () => {
  const signals = readJson('profiles/me442/signals.json');
  const mapping = readJson('profiles/me442/mapping.json');
  for (const f of vectors.profiles.me442) {
    const got = decodeThroughMapping(signals, mapping, f);
    assert.deepEqual(Object.keys(got).sort(), Object.keys(f.expect).sort(), f.name);
    for (const [ch, v] of Object.entries(f.expect)) close(got[ch], v, `${f.name} / ${ch}`);
  }
});

test('committed seed profiles match the generator', async () => {
  for (const def of SEEDS) {
    const times = existingTimes(def);
    assert.ok(times, `${def.outDir}/profile.json exists`);
    const files = await renderProfile(def, times);
    for (const [name, content] of Object.entries(files)) {
      const committed = readFileSync(join(root, def.outDir, name));
      assert.equal(Buffer.compare(committed, Buffer.from(content)), 0, `${def.outDir}/${name} is out of date; run node tools/make_profile.mjs`);
    }
  }
  assert.equal(readFileSync(join(root, SEEDS_FILE), 'utf8'), renderSeedList(), `${SEEDS_FILE} is out of date`);
});

test('the seed list: ME442 first (the default), ids unique and valid, names short enough', () => {
  assert.equal(SEEDS[0].id, 'me442');
  assert.equal(new Set(SEEDS.map((s) => s.id)).size, SEEDS.length);
  for (const s of SEEDS) {
    assert.match(s.id, /^[a-z0-9_-]{1,32}$/, s.id);
    assert.ok(new TextEncoder().encode(s.name).length <= 64, s.name);
    assert.ok(CAN_BITRATES.includes(s.can.bitrate), `${s.id} bitrate`);
  }
});

test('the automatic mapping gives each seed table', () => {
  for (const def of SEEDS) {
    const layer = toSignalsLayer(parseDbc(decodeDbcBytes(readFileSync(join(root, def.dbc)))));
    const got = Object.fromEntries(Object.entries(autoMap(layer).channels).map(([ch, r]) => [ch, `${r.msg}:${r.signal}`]));
    const expected = Object.fromEntries(Object.entries(def.channels).map(([ch, r]) => [ch, `${r.msg}:${r.signal}`]));
    assert.deepEqual(got, expected, def.id);
  }
});

test('the EMU seed shows oil and fuel pressure in kPa (the DBC has bar)', () => {
  const mapping = readJson('profiles/emu_black/mapping.json');
  for (const ch of ['oil_press', 'fuel_press']) assert.deepEqual(mapping.channels[ch].convert, { from: 'bar', to: 'kPa', scale: 100, offset: 0 }, ch);
  assert.equal(mapping.channels.clt.convert, null);
});

test('mapping snapshot holds the definition at mapping time', () => {
  const signals = readJson('profiles/me442/signals.json');
  const mapping = buildMapping(signals, { clt: { msg: 772, signal: 'CLT' } });
  assert.deepEqual(mapping.snapshot.clt, {
    msg: 772, ext: false, signal: 'CLT',
    start: 32, len: 16, order: 'intel', signed: true, type: 'int', factor: 0.1, offset: 0, unit: 'deg C',
  });
  assert.throws(() => buildMapping(signals, { rpm: { msg: 769, signal: 'RPM' } }), /not found/);
});
