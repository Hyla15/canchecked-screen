// The backup file (web/js/profile/backup.js): what is in it, and that a damaged one is refused as
// a whole, with a message that says what is wrong.

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { test } from 'node:test';

import { root } from '../../tools/cli.mjs';
import { backgroundFiles, backupFileName, makeBackup, readBackup } from '../../web/js/profile/backup.js';
import { exportedFiles, makeExport } from '../../web/js/profile/files.js';

const read = (id, name) => readFileSync(join(root, 'profiles', id, name));
const json = (id, name) => JSON.parse(read(id, name).toString('utf8'));
const exported = (id) => makeExport({
  profile: json(id, 'profile.json'), mapping: json(id, 'mapping.json'), dbcBytes: new Uint8Array(read(id, 'source.dbc')), exportedAt: 'now',
});

const screen = { schema: 1, values: [{ key: 'rpm' }], pages: [{ layout: 'grid6' }], activePage: 0 };
const backup = (change = {}) => ({
  ...makeBackup({
    savedAt: '2026-12-17T08:00:00Z', firmware: '0.9.0', screen,
    device: { brightness: 120, rotation: 3, width: 466, panel: 'co5300' }, active: 'haltech', profiles: [exported('me442'), exported('haltech')],
  }),
  ...change,
});
const own = () => ({ ...exported('me442'), profile: { schema: 1, id: 'own', name: 'Own' }, dbc: null });
const readDoc = (doc) => readBackup(JSON.stringify(doc));

test('a backup read again gives every file of every profile', () => {
  const b = readDoc(backup());
  assert.equal(b.savedAt, '2026-12-17T08:00:00Z');
  assert.equal(b.firmware, '0.9.0');
  assert.deepEqual(b.screen, screen);
  assert.deepEqual(b.device, { brightness: 120, rotation: 3 }, 'only what can be set');
  assert.equal(b.active, 'haltech');
  for (const [i, id] of ['me442', 'haltech'].entries()) {
    const files = exportedFiles(b.profiles[i]);
    assert.deepEqual(files['profile.json'], json(id, 'profile.json'));
    assert.deepEqual(files['signals.json'], json(id, 'signals.json'));
    assert.deepEqual(files['mapping.json'].channels, json(id, 'mapping.json').channels);
    assert.deepEqual([...files['source.dbc']], [...read(id, 'source.dbc')]);
  }
  assert.equal(backupFileName('2026-12-17T08:00:00Z'), 'dashboard-2026-12-17.backup.json');
});

test('touch is in a backup when the dashboard has it; a backup from before leaves it as it is', () => {
  const withTouch = (touch) => makeBackup({
    savedAt: '2026-12-21T08:00:00Z', firmware: '0.9.2', screen,
    device: { brightness: 120, rotation: 3, touch, width: 466 }, active: 'haltech', profiles: [exported('haltech')],
  });
  assert.deepEqual(readDoc(withTouch(false)).device, { brightness: 120, rotation: 3, touch: false });
  assert.deepEqual(readDoc(withTouch(true)).device, { brightness: 120, rotation: 3, touch: true });
  assert.deepEqual(readDoc(withTouch('yes')).device, { brightness: 120, rotation: 3 }, 'no touch that is none');
  assert.deepEqual(readDoc(withTouch(undefined)).device, { brightness: 120, rotation: 3 });
  const withHot = (hot) => ({ ...withTouch(true), device: { brightness: 120, rotation: 3, hot } });
  assert.deepEqual(readDoc(withHot({ dim: true, limitC: 85, dimmed: true })).device, { brightness: 120, rotation: 3, hot: { dim: true, limitC: 85 } });
  assert.deepEqual(readDoc(withHot({ dim: 'yes', limitC: 500 })).device, { brightness: 120, rotation: 3, hot: { dim: false, limitC: 80 } });
});

test('of the motion sensor the settings are in a backup, but not that it is levelled', () => {
  const doc = makeBackup({
    savedAt: '2026-12-22T10:00:00Z', firmware: '1.0.0', screen,
    device: { brightness: 120, rotation: 3, motion: { sensor: true, levelled: true, filter: 'quick', turn: -25 } }, active: 'haltech', profiles: [exported('haltech')],
  });
  assert.deepEqual(readDoc(doc).device, { brightness: 120, rotation: 3, motion: { filter: 'quick', turn: -25 } });
});

test('what is logged is in a backup, with the rest of the screen settings; the logs are not', () => {
  const log = { auto: false, minutes: 30, rate: 20, maxMB: 8, touch: false, values: ['rpm', 'g_lat'] };
  const doc = makeBackup({ savedAt: '2026-12-23T10:00:00Z', firmware: '1.0.0', screen: { ...screen, log }, device: { brightness: 120, rotation: 3 }, active: 'haltech', profiles: [exported('haltech')] });
  assert.deepEqual(readDoc(doc).screen.log, log);
  assert.deepEqual(Object.keys(doc), ['format', 'schema', 'savedAt', 'firmware', 'screen', 'device', 'active', 'profiles']);
});

test('a profile without a DBC', () => {
  const b = readDoc(backup({ active: 'own', profiles: [own()] }));
  assert.deepEqual(Object.keys(exportedFiles(b.profiles[0])).sort(), ['mapping.json', 'profile.json', 'signals.json']);
});

test('what is no backup', () => {
  const whole = JSON.stringify(backup());
  assert.throws(() => readBackup(whole.slice(0, whole.length / 2)), /only a part of one/);
  assert.throws(() => readBackup('null'), /not a backup of this dashboard/);
  assert.throws(() => readDoc([]), /not a backup of this dashboard/);
  assert.throws(() => readDoc(exported('me442')), /holds one profile, not a backup/);
  assert.throws(() => readDoc(backup({ schema: 2 })), /newer version/);
});

test('a damaged backup is refused, whichever part it is', () => {
  const refused = (change, why) => assert.throws(() => readDoc(backup(change)), why);
  refused({ screen: null }, /no screen settings/);
  refused({ screen: { ...screen, pages: [] } }, /no screen settings/);
  refused({ screen: { pages: screen.pages } }, /no screen settings/);
  refused({ device: undefined }, /brightness or the rotation/);
  refused({ device: { brightness: 256, rotation: 0 } }, /brightness or the rotation/);
  refused({ device: { brightness: 10, rotation: 4 } }, /brightness or the rotation/);
  refused({ profiles: [] }, /no profiles/);
  refused({ profiles: undefined }, /no profiles/);
  refused({ active: 'emu_black' }, /profile that was in use is not in it/);
  refused({ profiles: [exported('haltech'), exported('haltech')] }, /same profile twice/);
  refused({ profiles: [null] }, /in the profile "without a name"/);
  refused({ profiles: [{ profile: { name: { toString: 1 } } }] }, /in the profile "without a name"/);

  const changed = (fn) => {
    const p = exported('haltech');
    fn(p);
    return { profiles: [p] };
  };
  refused(changed((p) => { p.profile.id = '../config'; }), /no usable name/);
  refused(changed((p) => { p.profile.name = ' '; }), /no usable name/);
  refused(changed((p) => { p.dbc.base64 = '?'; }), /The DBC in the profile file is damaged/);
  refused(changed((p) => { p.dbc = null; }), /is not the one that was saved/);
  // One other character in the DBC: still a DBC, but not yours.
  refused(changed((p) => {
    const text = Buffer.from(p.dbc.base64, 'base64').toString('latin1').replace('(0.1,0)', '(0.2,0)');
    p.dbc.base64 = Buffer.from(text, 'latin1').toString('base64');
  }), /is not the one that was saved/);
});

test('the pictures that the pages show', () => {
  const page = (background) => ({ layout: 'grid6', background });
  assert.deepEqual(backgroundFiles({ pages: [
    page({ type: 'gif', file: '2' }), page({ type: 'picture', file: '2' }), page({ type: 'picture', file: 1 }), page({ animal: 'cat' }),
    page(undefined), page({ type: 'picture' }), page({ type: 'theme', file: '3' }),
  ] }), ['2', '1']);
  // The screen settings of a backup can hold anything: the dashboard checks them, but after this.
  assert.deepEqual(backgroundFiles({ pages: [
    null, 5, { custom: { items: 'x' } }, { custom: { items: [null, 1, { type: 'picture' }, { type: 'picture', file: {} }, { type: 'picture', file: '7' }] } },
  ] }), ['7']);
});
