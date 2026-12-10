import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import {
  cleanVersion, makeId, uniqueName, nameFromFile, checkName, readDbc, makeProfileJson, makeExport, readExport,
  bytesToBase64, base64ToBytes, nowIso, exportFileName,
} from '../../web/js/profile/files.js';
import { root } from '../../tools/make_profile.mjs';

const me14Bytes = new Uint8Array(readFileSync(join(root, 'test/fixtures/ME1_4.dbc')));
const seedProfile = JSON.parse(readFileSync(join(root, 'profiles/me442/profile.json'), 'utf8'));
const seedMapping = JSON.parse(readFileSync(join(root, 'profiles/me442/mapping.json'), 'utf8'));
const seedSignals = JSON.parse(readFileSync(join(root, 'profiles/me442/signals.json'), 'utf8'));

test('ids and names', () => {
  assert.equal(makeId('EMU Black'), 'emu_black');
  assert.equal(makeId('Haltech_Broadcast_V2'), 'haltech_broadcast_v2');
  assert.equal(makeId('Motor Ü-Kaßel!'), 'motor_u_ka_el');
  assert.equal(makeId('ME442 (MX-5 NB)', ['me442_mx_5_nb']), 'me442_mx_5_nb_2');
  assert.equal(makeId('***'), 'profile');
  assert.ok(makeId('x'.repeat(80), []).length <= 32);
  assert.match(makeId('x'.repeat(80), ['x'.repeat(28)]), /^[a-z0-9_-]{1,32}$/);
  assert.equal(uniqueName('EMU', ['EMU', 'EMU (2)']), 'EMU (3)');
  assert.equal(nameFromFile('emu_black.dbc'), 'emu black');
  assert.equal(checkName('  '), 'Give the profile a name.');
  assert.match(checkName('é'.repeat(40)), /too long/);
  assert.equal(checkName('Haltech'), '');
  assert.equal(nowIso(new Date(Date.UTC(2026, 11, 10, 9, 5, 7, 123))), '2026-12-10T09:05:07Z');
  assert.equal(cleanVersion('HIPBNYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYYY/4/%%%/4/'), '');
  assert.equal(cleanVersion(' 2.1 '), '2.1');
});

test('readDbc: signals, and a clear error for other files', () => {
  const { signals, warnings } = readDbc(me14Bytes);
  assert.deepEqual(signals, seedSignals);
  assert.deepEqual(warnings, []);
  assert.throws(() => readDbc(new TextEncoder().encode('hello world')), /no CAN signals/);
});

test('profile.json made in the browser matches the seed', async () => {
  const { dbc } = readDbc(me14Bytes);
  const p = await makeProfileJson({
    id: 'me442', name: 'ME442 (MX-5 NB)', source: { fileName: 'ME1_4.dbc', bytes: me14Bytes, version: dbc.version },
    createdAt: seedProfile.createdAt,
  });
  assert.deepEqual(p, seedProfile);
  const own = await makeProfileJson({ id: 'own', name: ' Own ', createdAt: 'x', can: { bitrate: 1000000, bitrateMode: 'fixed' } });
  assert.equal(own.source, undefined);
  assert.equal(own.name, 'Own');
  assert.deepEqual(own.can, { bitrate: 1000000, bitrateMode: 'fixed' });
});

test('export and import keep the whole profile', () => {
  const file = makeExport({ profile: seedProfile, mapping: seedMapping, dbcBytes: me14Bytes, exportedAt: 'now' });
  assert.equal(exportFileName(seedProfile), 'me442.profile.json');
  const back = readExport(JSON.stringify(file));
  assert.deepEqual(back.profile, seedProfile);
  assert.deepEqual(back.mapping.channels, seedMapping.channels);
  assert.deepEqual(back.mapping.snapshot, seedMapping.snapshot);
  assert.deepEqual([...back.dbcBytes], [...me14Bytes]);
  assert.deepEqual(back.signals, seedSignals);

  const none = readExport(JSON.stringify(makeExport({ profile: { ...seedProfile, source: undefined }, mapping: null, exportedAt: 'now' })));
  assert.equal(none.dbcBytes, null);
  assert.deepEqual(none.signals.messages, []);
  assert.deepEqual(none.mapping.manual, []);

  assert.throws(() => readExport('{'), /not JSON/);
  assert.throws(() => readExport('{"format":"other"}'), /not a profile file/);
  assert.throws(() => readExport(JSON.stringify({ ...file, schema: 2 })), /newer version/);
  assert.throws(() => readExport(JSON.stringify({ ...file, profile: null })), /incomplete/);
});

test('base64 of large and binary data', () => {
  const bytes = new Uint8Array(100000).map((_, i) => (i * 7919) & 0xff);
  assert.deepEqual([...base64ToBytes(bytesToBase64(bytes))], [...bytes]);
});
