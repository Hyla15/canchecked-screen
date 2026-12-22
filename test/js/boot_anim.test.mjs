// The startup screen: the animation format (web/js/model/boot_anim.js), the built-in
// animals (tools/make_boot_animals.mjs, committed as assets/boot/<animal>.anim) and the
// "startup" setting (web/js/model/startup.js). test/test_boot_anim checks the firmware's side.

import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { test } from 'node:test';

import { decodeAnimation, encodeAnimation, firstFrameFile, rgb565, rgbFrom565 } from '../../web/js/model/boot_anim.js';
import {
  ANIMALS, ANIMATIONS, SECONDS_DEFAULT, SECONDS_MAX, SECONDS_MIN, normalizeStartup,
} from '../../web/js/model/startup.js';
import { ANIMAL_NAMES, FRAMES, FRAME_MS, SIZE, makeAnimation } from '../../tools/make_boot_animals.mjs';

const RED = 0xf800;
const GREEN = 0x07e0;
const BLUE = 0x001f;

test('RGB565', () => {
  assert.equal(rgb565(255, 0, 0), RED);
  assert.equal(rgb565(0, 255, 0), GREEN);
  assert.equal(rgb565(0, 0, 255), BLUE);
  assert.deepEqual(rgbFrom565(rgb565(255, 255, 255)), [255, 255, 255]);
  assert.deepEqual(rgbFrom565(0), [0, 0, 0]);
});

test('the tiny file the firmware test reads (test/test_boot_anim)', () => {
  const bytes = encodeAnimation({
    width: 3, height: 2, frameMs: 50,
    frames: [[RED, RED, RED, RED, GREEN, GREEN], [BLUE, BLUE, BLUE, BLUE, BLUE, RED]],
  });
  assert.deepEqual(Array.from(bytes), [
    0x44, 0x42, 0x41, 0x31, 0x03, 0x00, 0x02, 0x00, 0x02, 0x00, 0x32, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x00, 0xf8, 0xe0, 0x07, 0x1f, 0x00, 0x22, 0x00, 0x00, 0x00, 0x26, 0x00, 0x00, 0x00, 0x2a, 0x00,
    0x00, 0x00, 0x04, 0x00, 0x02, 0x01, 0x05, 0x02, 0x01, 0x00,
  ]);
  const a = decodeAnimation(bytes);
  assert.deepEqual([a.width, a.height, a.frameCount, a.frameMs], [3, 2, 2, 50]);
  assert.deepEqual(Array.from(a.frame(0)), [RED, RED, RED, RED, GREEN, GREEN]);
  assert.deepEqual(Array.from(a.frame(1)), [BLUE, BLUE, BLUE, BLUE, BLUE, RED]);
});

// As the firmware's GET /api/background/<id>?first=1 (test/test_boot_anim checks the same bytes).
test('a file of the first frame only', async () => {
  const tiny = encodeAnimation({
    width: 3, height: 2, frameMs: 50,
    frames: [[RED, RED, RED, RED, GREEN, GREEN], [BLUE, BLUE, BLUE, BLUE, BLUE, RED]],
  });
  assert.deepEqual(Array.from(firstFrameFile(tiny)), [
    0x44, 0x42, 0x41, 0x31, 0x03, 0x00, 0x02, 0x00, 0x01, 0x00, 0x32, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x00, 0xf8, 0xe0, 0x07, 0x1f, 0x00, 0x1e, 0x00, 0x00, 0x00, 0x22, 0x00, 0x00, 0x00,
    0x04, 0x00, 0x02, 0x01,
  ]);
  const cat = await readFile(new URL('../../assets/boot/cat.anim', import.meta.url));
  const a = decodeAnimation(cat);
  const b = decodeAnimation(firstFrameFile(cat));
  assert.deepEqual([b.width, b.height, b.frameCount, b.frameMs], [a.width, a.height, 1, a.frameMs]);
  assert.deepEqual(b.palette, a.palette);
  assert.deepEqual(Array.from(b.frame(0)), Array.from(a.frame(0)));
  assert.throws(() => firstFrameFile(new Uint8Array([1, 2, 3])));
});

test('encoding stops as soon as the file is too large', () => {
  const frames = [[RED, GREEN], [GREEN, RED]];
  const anim = { width: 2, height: 1, frameMs: 50, frames };
  const { length } = encodeAnimation(anim);
  assert.equal(encodeAnimation(anim, length).length, length, 'just fits');
  assert.equal(encodeAnimation(anim, length - 1), null, 'one byte too many: the palette counts too');
  // The second frame is never looked at.
  const broken = { get length() { throw new Error('read'); } };
  assert.equal(encodeAnimation({ ...anim, frames: [frames[0], broken] }, 30), null);
});

test('long runs are split at 255', () => {
  const frame = new Array(600).fill(BLUE);
  const a = decodeAnimation(encodeAnimation({ width: 600, height: 1, frameMs: 10, frames: [frame] }));
  assert.deepEqual(Array.from(a.frame(0)), frame);
});

test('broken files are refused', () => {
  const good = encodeAnimation({ width: 2, height: 1, frameMs: 10, frames: [[RED, GREEN]] });
  assert.throws(() => decodeAnimation(new Uint8Array(0)), /not a startup animation/);
  for (let n = 0; n < good.length; n++) {
    assert.throws(() => decodeAnimation(good.slice(0, n)).frame(0), undefined, `cut at ${n}`);
  }
  const badIndex = good.slice();
  badIndex[badIndex.length - 1] = 9;
  assert.throws(() => decodeAnimation(badIndex).frame(0), /bad frame data/);
  assert.throws(() => encodeAnimation({ width: 2, height: 1, frameMs: 10, frames: [[RED]] }), /wrong number/);
});

test('the web page offers the animals the generator makes', () => {
  assert.deepEqual(ANIMALS.map((a) => a.value), ANIMAL_NAMES);
  assert.deepEqual(ANIMATIONS, [...ANIMAL_NAMES, 'custom', 'off']);
});

for (const name of ANIMAL_NAMES) {
  test(`the committed ${name} is what the generator makes`, async () => {
    const committed = await readFile(new URL(`../../assets/boot/${name}.anim`, import.meta.url));
    const made = makeAnimation(name);
    assert.ok(Buffer.from(made).equals(committed), 'run: node tools/make_boot_animals.mjs');
    const a = decodeAnimation(committed);
    assert.deepEqual([a.width, a.height, a.frameCount, a.frameMs], [SIZE, SIZE, FRAMES, FRAME_MS]);
    assert.ok(committed.length < 64 * 1024, `${committed.length} bytes`);  // small next to the 3 MB app
    for (let f = 0; f < a.frameCount; f++) {
      const px = a.frame(f);
      assert.equal(px[0], 0, 'black around the animal');
      assert.ok(px.filter((c) => c !== 0).length > px.length / 5, 'an animal in the middle');
    }
    assert.notDeepEqual(a.frame(0), a.frame(FRAMES / 4), 'it turns');
  });
}

test('the setting, as the firmware reads it', () => {
  assert.deepEqual(normalizeStartup(undefined), { animation: 'raccoon', seconds: SECONDS_DEFAULT });
  assert.deepEqual(normalizeStartup({ animation: 'off', seconds: 2 }), { animation: 'off', seconds: 2 });
  assert.deepEqual(normalizeStartup({ animation: 'monkey', seconds: 3 }), { animation: 'monkey', seconds: 3 });
  assert.deepEqual(normalizeStartup({ animation: 'custom' }), { animation: 'custom', seconds: SECONDS_DEFAULT });
  assert.deepEqual(normalizeStartup({ animation: 'pedro', seconds: 60 }), { animation: 'raccoon', seconds: SECONDS_MAX });
  assert.deepEqual(normalizeStartup({ seconds: 0.2 }), { animation: 'raccoon', seconds: SECONDS_MIN });
  assert.deepEqual(normalizeStartup({ animation: 'off', sweep: true }), { animation: 'off', seconds: SECONDS_DEFAULT, sweep: true });
  assert.deepEqual(normalizeStartup({ sweep: false }), { animation: 'raccoon', seconds: SECONDS_DEFAULT });
  assert.deepEqual(normalizeStartup({ seconds: '4' }), { animation: 'raccoon', seconds: SECONDS_DEFAULT });
});
