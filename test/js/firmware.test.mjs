import { test } from 'node:test';
import assert from 'node:assert/strict';
import { checkFirmware, compareVersions, findFirmwareId, parseFirmwareId } from '../../web/js/model/firmware.js';

const EXPECT = { chipId: 9, app: 'canchecked-screen', hw: 'esp32s3-16mb' };

// A minimal app image: header with chip id, app descriptor magic, and a marker later on.
function image({ magic = 0xe9, chip = 9, desc = 0xabcd5432, marker = '#CANDASH-FW#app=canchecked-screen;hw=esp32s3-16mb;ver=0.3.1;', size = 4096 } = {}) {
  const b = new Uint8Array(size);
  b[0] = magic;
  b[12] = chip & 0xff;
  b[13] = chip >> 8;
  b[32] = desc & 0xff;
  b[33] = (desc >> 8) & 0xff;
  b[34] = (desc >> 16) & 0xff;
  b[35] = (desc >>> 24) & 0xff;
  if (marker) {
    const at = 1000;
    for (let i = 0; i < marker.length; i++) b[at + i] = marker.charCodeAt(i);
    b[at + marker.length] = 0;
  }
  return b;
}

test('accepts dashboard firmware and reads its version', () => {
  const r = checkFirmware(image(), EXPECT);
  assert.equal(r.ok, true);
  assert.deepEqual(r.id, { app: 'canchecked-screen', hw: 'esp32s3-16mb', version: '0.3.1' });
});

test('refuses wrong files with a clear reason', () => {
  assert.match(checkFirmware(new Uint8Array(10), EXPECT).error, /too small/);
  assert.match(checkFirmware(image({ magic: 0x50 }), EXPECT).error, /not a firmware file/);
  assert.match(checkFirmware(image({ chip: 0 }), EXPECT).error, /for an ESP32; the dashboard is an ESP32-S3/);
  assert.match(checkFirmware(image({ desc: 0 }), EXPECT).error, /bootloader or a full flash image/);
  assert.match(checkFirmware(image({ marker: null }), EXPECT).error, /not CAN dashboard firmware/);
  assert.match(checkFirmware(image({ marker: '#CANDASH-FW#app=canchecked-screen;hw=other;ver=1;' }), EXPECT).error, /other hardware/);
  assert.match(checkFirmware(image({ marker: '#CANDASH-FW#app=else;hw=esp32s3-16mb;ver=1;' }), EXPECT).error, /'else'/);
});

test('skips a marker without fields (the prefix used in code) and finds the real one', () => {
  const b = image();
  const fake = '#CANDASH-FW#';
  for (let i = 0; i < fake.length; i++) b[200 + i] = fake.charCodeAt(i);
  b[200 + fake.length] = 0;
  assert.equal(findFirmwareId(b).version, '0.3.1');
  assert.equal(parseFirmwareId('app=a;hw=b'), null);
});

test('version order', () => {
  assert.equal(compareVersions('0.3.1', '0.3.0'), 1);
  assert.equal(compareVersions('0.3.0', '0.3.0-dev'), 1);
  assert.equal(compareVersions('0.3.0-dev', '0.3.0-dev'), 0);
  assert.equal(compareVersions('0.10.0', '0.9.9'), 1);
  assert.equal(compareVersions('1.0', '1.0.0'), 0);
  assert.equal(compareVersions('0.2.9', '0.3.0-dev'), -1);
  assert.equal(compareVersions('0.3.0-dev', '0.3.0'), -1);
  assert.equal(compareVersions('0.3.0-a', '0.3.0-b'), -1);
  assert.equal(compareVersions('0.3.0-b', '0.3.0-a'), 1);
});
