import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import {
  cleanVersion, makeId, uniqueName, nameFromFile, checkName, readDbc, makeProfileJson, makeExport, readExport,
  bytesToBase64, base64ToBytes, nowIso, exportFileName, newProfileFiles,
} from '../../web/js/profile/files.js';
import { root } from '../../tools/cli.mjs';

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
  const read = (text, opts) => readDbc(typeof text === 'string' ? new TextEncoder().encode(text) : Uint8Array.from(text), opts);
  for (const [text, why] of [
    ['hello world', /no CAN signals.*BO_ and SG_/], ['', /empty.*again/], [' \n\r\n', /empty/],
    ['\n<HTML><body>', /web page.*choose that one/], ['<?xml version="1.0"?><NetworkDefinition/>', /XML/], ['{ "a": 1 }', /JSON/],
    ['{ "format": "canchecked-profile", "schema": 1 }', /Import a profile file/], ['%PDF-1.7', /PDF/],
    [[0x50, 0x4b, 3, 4], /zip file.*Unpack/], [[0x1f, 0x8b, 8, 0], /packed file.*Unpack/],
    ['BO_ 1 A: 8 X\n', /no signals that the dashboard can use/], ['BO_ 1 A: 64 X\n SG_ S : 256|8@1+ (1,0) [0|0] "" X\n', /cannot|can use\. Signal S .* CAN FD/],
    [`BO_ 1 A: 8 X\n${' SG_ S : 0|8@1+ (1,0) [0|0] "" X\n'.repeat(8001)}`, /8001 signals, more than the dashboard can keep/],
  ]) assert.throws(() => read(text), why);
  assert.throws(() => readDbc(new Uint8Array(4 * 1024 * 1024 + 1)), /larger than 4 MB/);
  // The DBC of a profile that exists keeps working.
  const cut = 'BO_ 1 A: 8 X\n SG_ S : 0|8@1+ (1,0) [0|0] "" X\nCM_ "half';
  assert.throws(() => read(cut), /stops halfway/);
  assert.equal(read(cut, { inUse: true }).signals.messages[0].signals.length, 1);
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
  assert.throws(() => readExport(JSON.stringify({ ...file, dbc: { base64: '?' } })), /The DBC in the profile file is damaged/);
});

test('base64 of large and binary data', () => {
  const bytes = new Uint8Array(100000).map((_, i) => (i * 7919) & 0xff);
  assert.deepEqual([...base64ToBytes(bytesToBase64(bytes))], [...bytes]);
});

test('a new profile from a DBC: the files the Profiles tab sends', async () => {
  const frames = [{ id: 0x300, ext: false, dlc: 8, data: 'DC05000000000000', n: 5 }];  // only ME1_1: 1500 rpm
  const r = await newProfileFiles({
    name: 'ME442 bench', fileName: 'ME1_4.dbc', bytes: me14Bytes, frames, taken: ['me442_bench'], createdAt: '2026-12-14T20:00:00Z',
  });
  assert.equal(r.id, 'me442_bench_2');
  assert.deepEqual(Object.keys(r.files), ['source.dbc', 'signals.json', 'mapping.json', 'profile.json']);
  assert.equal(r.files['source.dbc'], me14Bytes);
  assert.equal(r.files['mapping.json'], r.mapping);
  const p = r.files['profile.json'];
  assert.equal(p.name, 'ME442 bench');
  assert.equal(p.source.fileName, 'ME1_4.dbc');
  assert.deepEqual(p.can, { bitrate: 500000, bitrateMode: 'auto' });
  // With frames on the bus, only channels in received messages are mapped; the rest are
  // reported as not received.
  assert.ok(r.auto.live);
  assert.deepEqual(Object.keys(r.auto.channels).sort(), ['iat', 'map', 'rpm', 'tps']);
  assert.equal(r.auto.found.find((f) => f.channel === 'rpm').value, 1500);
  assert.ok(r.auto.notReceived.some((n) => n.channel === 'clt'));
  // Without frames: mapped by name only, as the seed profile.
  const all = await newProfileFiles({ name: 'x', fileName: 'ME1_4.dbc', bytes: me14Bytes, can: { bitrate: 250000, bitrateMode: 'fixed' } });
  assert.deepEqual(Object.keys(all.mapping.channels).sort(), Object.keys(seedMapping.channels).sort());
  assert.deepEqual(all.files['profile.json'].can, { bitrate: 250000, bitrateMode: 'fixed' });
});
