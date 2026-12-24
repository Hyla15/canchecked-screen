// Page backgrounds (web/js/model/background.js) as the firmware reads them
// (lib/dashcore/src/dashcore/background.h, screen_config.cpp), and a picture or GIF made into
// a background file the way the Display tab does it (decodeGif, then buildStartupAnimation
// with the longer GIF length of a background).

import assert from 'node:assert/strict';
import { test } from 'node:test';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';

import {
  ANIMALS, ANIMAL_SIZES, BACKGROUND_FILES, BACKGROUND_TYPES, MAX_DARKEN, baseColor, normalizeBackground, storedBackground,
  usesFile,
} from '../../web/js/model/background.js';
import { DEFAULT_SIZE, SIZE_SCALES, sizeScale } from '../../web/js/model/critter_frames.js';
import { decodeAnimation, encodeAnimation } from '../../web/js/model/boot_anim.js';
import { decodeGif } from '../../web/js/model/gif.js';
import { MAX_UPLOAD_BYTES, buildStartupAnimation } from '../../web/js/model/startup_upload.js';
import { installBrowser } from './fake_browser.mjs';
import { makeGif } from './gif_maker.mjs';
import { pictureOf } from '../../web/js/pages/background_view.js';
import { root } from '../../tools/cli.mjs';

const header = readFileSync(join(root, 'lib/dashcore/src/dashcore/background.h'), 'utf8');
const source = readFileSync(join(root, 'lib/dashcore/src/dashcore/background.cpp'), 'utf8');
const animHeader = readFileSync(join(root, 'lib/dashcore/src/dashcore/boot_anim.h'), 'utf8');
const constant = (name, text = header) => Number(text.match(new RegExp(`${name} = (\\d+)`))[1]);
const critters = readFileSync(join(root, 'lib/dashcore/src/dashcore/critters.cpp'), 'utf8');

test('the limits and names are the firmware\'s', () => {
  assert.equal(BACKGROUND_FILES.length, constant('kBackgroundFiles'));
  assert.equal(MAX_DARKEN, constant('kMaxDarken'));
  assert.equal(MAX_UPLOAD_BYTES, constant('kMaxUploadedAnimBytes', animHeader));
  // The types the firmware knows, no more and no less: the theme colour, a picture, a GIF.
  assert.deepEqual(BACKGROUND_TYPES.map((t) => t.value), ['theme', 'picture', 'gif']);
  assert.match(header, /enum class BackgroundType : uint8_t \{ Theme, Picture, Gif \};/);
  for (const t of BACKGROUND_TYPES) assert.match(source, new RegExp(`return "${t.value}";`));
  for (const a of ANIMALS.slice(1)) assert.match(source, new RegExp(`return "${a.value}";`));
  assert.match(header, /bool enabled = true;\s+uint16_t speed = 10;\s+uint16_t rpm = 2500;/);
  // The animal sizes: as many, the same default, the same scales.
  assert.equal(ANIMAL_SIZES.length, constant('kCritterSizes'));
  assert.equal(SIZE_SCALES.length, constant('kCritterSizes'));
  assert.equal(DEFAULT_SIZE, constant('kCritterDefaultSize'));
  const scales = critters.match(/kScales\[kCritterSizes\] = \{([^}]*)\}/)[1].split(',').map((x) => parseFloat(x));
  assert.deepEqual(scales, SIZE_SCALES);
  assert.equal(sizeScale(DEFAULT_SIZE), 2);
  assert.equal(sizeScale(0), 2);
  assert.equal(sizeScale(9), 2);
});

test('only what differs from the default is stored', () => {
  assert.equal(storedBackground(undefined), undefined);
  assert.equal(storedBackground({ type: 'theme' }), undefined);
  assert.deepEqual(storedBackground({ type: 'gif', file: 2, darken: 35, animal: 'cat' }), { type: 'gif', file: '2', darken: 35, animal: 'cat' });
  // A file and darkening only for a picture or GIF; the size only with an animal.
  assert.deepEqual(storedBackground({ type: 'theme', file: '1', darken: 20, animal: 'monkey' }), { animal: 'monkey' });
  assert.deepEqual(storedBackground({ type: 'picture', darken: 500 }), { type: 'picture', darken: MAX_DARKEN });
  assert.deepEqual(storedBackground({ animal: 'cat', animalSize: 5 }), { animal: 'cat', animalSize: 5 });
  assert.deepEqual(storedBackground({ animal: 'cat', animalSize: DEFAULT_SIZE }), { animal: 'cat' });
  assert.equal(storedBackground({ animalSize: 1 }), undefined);
  assert.deepEqual(storedBackground({ animal: 'raccoon', animalSize: 0.6 }), { animal: 'raccoon', animalSize: 1 });
  assert.deepEqual(storedBackground({ animal: 'raccoon', animalSize: 42 }), { animal: 'raccoon', animalSize: 5 });
  // What this page does not know falls back, as the firmware does (also the "color" type of
  // an early test version of this branch).
  assert.deepEqual(normalizeBackground({ type: 'hologram', file: '33', animal: 'dragon', animalSize: 'big' }),
    { type: 'theme', file: '', darken: 0, animal: '', animalSize: DEFAULT_SIZE });
  assert.equal(normalizeBackground({ type: 'gif', file: 32 }).file, '32');
  assert.equal(normalizeBackground({ type: 'gif', file: '07' }).file, '');
  assert.equal(storedBackground({ type: 'color', color: '#102030' }), undefined);
});

test('the colour under everything, and when a file is shown', () => {
  const theme = { background: '#0a0b0c' };
  assert.equal(baseColor(theme), '#0A0B0C');
  assert.equal(baseColor({}), '#000000');
  assert.ok(usesFile({ type: 'picture', file: '3' }));
  assert.ok(!usesFile({ type: 'picture' }));
  assert.ok(!usesFile({ type: 'theme', file: '3' }));
});

// A GIF of `count` frames of `delay` hundredths of a second: a dot moving along a stripe.
function movingDot(count, delay) {
  const w = 40;
  const h = 30;
  const frames = Array.from({ length: count }, (_, k) => {
    const indices = new Array(w * h).fill(0);
    for (let x = 0; x < w; x++) indices[15 * w + x] = 1;
    indices[15 * w + (k % w)] = 2;
    return { indices, delay };
  });
  return makeGif({ width: w, height: h, palette: [[0, 0, 0], [40, 80, 160], [255, 200, 0]], frames });
}

test('a GIF background loops with its own timing, longer than the startup screen', () => {
  const gif = movingDot(100, 10);  // 10 seconds at 100 ms
  const screen = { w: 466, h: 466, round: true };
  const startup = buildStartupAnimation(decodeGif(gif, { maxMs: 5000 }), { fit: 'fill', screen });
  const bg = buildStartupAnimation(decodeGif(gif, { maxMs: 20000 }), { fit: 'fill', screen, maxMs: 20000 });
  assert.equal(startup.frameMs, 100);
  assert.equal(startup.frameCount, 50, 'the startup screen stops at 5 s');
  assert.equal(bg.frameMs, 100);
  assert.equal(bg.frameCount, 100, 'the background keeps all 10 s');
  assert.ok(bg.bytes.length <= MAX_UPLOAD_BYTES);
  const a = decodeAnimation(bg.bytes);
  assert.deepEqual([a.frameCount, a.frameMs], [100, 100]);
  assert.ok(a.width <= screen.w && a.height <= screen.h);
  // "Fill": the stripe reaches both edges of the screen.
  const f = a.frame(0);
  const row = Math.floor(a.height / 2);
  assert.notEqual(f[row * a.width], 0);
  assert.notEqual(f[row * a.width + a.width - 1], 0);
});

test('a picture background is one frame, even from a GIF', () => {
  const g = decodeGif(movingDot(20, 10), { maxMs: 1 });
  assert.equal(g.frames.length, 1);
  const built = buildStartupAnimation({ ...g, frames: [g.frames[0]] }, { fit: 'whole', screen: { w: 466, h: 466, round: true }, maxMs: 20000 });
  assert.equal(built.frameCount, 1);
  assert.equal(decodeAnimation(built.bytes).frameCount, 1);
});

// Every frame that was drawn stayed as a canvas, of every file: 387 MB for four GIFs of two minutes.
test('the previews keep the drawn frames of a GIF up to a limit', () => {
  const browser = installBrowser();
  try {
    const made = [];
    const create = document.createElement.bind(document);
    document.createElement = (tag) => {
      const el = create(tag);
      if (tag === 'canvas') made.push(el);
      return el;
    };
    const frames = Array.from({ length: 60 }, (_, i) => new Array(466 * 466).fill(i));
    const picture = pictureOf(encodeAnimation({ width: 466, height: 466, frameMs: 50, frames }));
    for (let round = 0; round < 2; round++) {
      for (let i = 0; i < picture.count; i++) assert.equal(picture.frame(i).width, 466, 'drawn when it is asked for');
    }
    const bytes = made.reduce((sum, c) => sum + c.width * c.height * 4, 0);
    assert.ok(bytes <= 32 * 1024 * 1024, `${bytes} bytes`);
    const n = made.length;
    picture.frame(59);
    assert.equal(made.length, n, 'a frame that is there is not made again');
  } finally {
    browser.uninstall();
  }
});
