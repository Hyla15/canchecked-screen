// Your own startup screen: reading GIFs (web/js/model/gif.js) and turning a picture into the
// animation the dashboard plays (web/js/model/startup_upload.js). The GIFs are made by a small
// encoder (gif_maker.mjs), so the decoder is checked against known pixels.

import assert from 'node:assert/strict';
import { test } from 'node:test';

import { decodeAnimation, rgb565 } from '../../web/js/model/boot_anim.js';
import { decodeGif } from '../../web/js/model/gif.js';
import {
  MAX_FRAME_MS, MAX_UPLOAD_BYTES, buildStartupAnimation, fitFrame, placement, reduceColors, retime, screenOf,
} from '../../web/js/model/startup_upload.js';
import { makeGif } from './gif_maker.mjs';

const RED = [255, 0, 0];
const GREEN = [0, 255, 0];
const BLUE = [0, 0, 255];
const WHITE = [255, 255, 255];
const px = (rgba, w, x, y) => Array.from(rgba.subarray((y * w + x) * 4, (y * w + x) * 4 + 4));

// ---- GIF ---------------------------------------------------------------------------

test('GIF: frames drawn over each other, transparency, delays', () => {
  const gif = makeGif({
    width: 4, height: 4, palette: [RED, GREEN, BLUE, WHITE],
    frames: [
      { indices: Array(16).fill(0), delay: 5 },
      { indices: [1, 3, 3, 2], left: 1, top: 1, w: 2, h: 2, transparent: 3, delay: 1 },
    ],
  });
  const g = decodeGif(gif);
  assert.equal(g.width, 4);
  assert.equal(g.frames.length, 2);
  assert.equal(g.frames[0].delayMs, 50);
  assert.equal(g.frames[1].delayMs, 100, 'under 20 ms plays as 100 ms');
  const f = g.frames[1].rgba;
  assert.deepEqual(px(f, 4, 0, 0), [255, 0, 0, 255]);
  assert.deepEqual(px(f, 4, 1, 1), [0, 255, 0, 255]);
  assert.deepEqual(px(f, 4, 2, 1), [255, 0, 0, 255], 'transparent: the frame below shows');
  assert.deepEqual(px(f, 4, 2, 2), [0, 0, 255, 255]);
  assert.deepEqual(px(g.frames[0].rgba, 4, 1, 1), [255, 0, 0, 255], 'earlier frames are copies');
});

test('GIF: disposal to background and to previous', () => {
  const g = decodeGif(makeGif({
    width: 3, height: 1, palette: [RED, GREEN, BLUE, WHITE],
    frames: [
      { indices: [0, 0, 0] },
      { indices: [1], left: 1, w: 1, h: 1, disposal: 2 },  // cleared after it was shown
      { indices: [2], left: 2, w: 1, h: 1, disposal: 3 },  // put back as it was before it
      { indices: [3], left: 0, w: 1, h: 1 },
    ],
  }));
  assert.deepEqual(px(g.frames[1].rgba, 3, 1, 0), [0, 255, 0, 255]);
  assert.deepEqual(px(g.frames[2].rgba, 3, 1, 0), [0, 0, 0, 0], 'cleared to see-through');
  assert.deepEqual(px(g.frames[2].rgba, 3, 2, 0), [0, 0, 255, 255]);
  assert.deepEqual(px(g.frames[3].rgba, 3, 2, 0), [255, 0, 0, 255], 'restored');
  assert.deepEqual(px(g.frames[3].rgba, 3, 0, 0), [255, 255, 255, 255]);
});

test('GIF: interlaced rows', () => {
  const indices = [0, 1, 2, 3, 0, 1, 2, 3, 0, 1];
  const g = decodeGif(makeGif({ width: 1, height: 10, palette: [RED, GREEN, BLUE, WHITE], frames: [{ indices, interlace: true }] }));
  const colours = [RED, GREEN, BLUE, WHITE];
  indices.forEach((ix, y) => assert.deepEqual(px(g.frames[0].rgba, 1, 0, y), [...colours[ix], 255], `row ${y}`));
});

test('GIF: large picture, 12-bit codes and a full code table', () => {
  let seed = 7;
  const random = () => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) % 16;
  const width = 160;
  const height = 120;
  const indices = Array.from({ length: width * height }, random);
  const palette = Array.from({ length: 16 }, (_, i) => [i * 16, 255 - i * 16, (i * 37) & 255]);
  const g = decodeGif(makeGif({ width, height, palette, frames: [{ indices }] }));
  for (let i = 0; i < indices.length; i += 97) {
    assert.deepEqual(Array.from(g.frames[0].rgba.subarray(i * 4, i * 4 + 3)), palette[indices[i]], `pixel ${i}`);
  }
});

test('GIF: refused, cut off, without trailer, stopped early', () => {
  assert.throws(() => decodeGif(new TextEncoder().encode('PNG...')), /not a GIF/);
  const gif = makeGif({ width: 2, height: 2, palette: [RED, GREEN], frames: [{ indices: [0, 1, 1, 0], delay: 50 }, { indices: [1, 1, 1, 1], delay: 50 }] });
  assert.throws(() => decodeGif(gif.slice(0, 20)), /cut off/);
  assert.equal(decodeGif(makeGif({ width: 1, height: 1, palette: [RED, GREEN], frames: [{ indices: [1] }], trailer: false })).frames.length, 1);
  assert.equal(decodeGif(gif, { maxMs: 400 }).frames.length, 1, 'the first frame already lasts 500 ms');
  const broken = (at, value) => { const b = gif.slice(); b[at] = value; return b; };
  const image = gif.indexOf(0x2c);
  assert.throws(() => decodeGif(broken(image, 0x55)), /The GIF is broken/);
  assert.throws(() => decodeGif(broken(image + 10, 1)), /The GIF is broken/, 'code size');
  assert.throws(() => decodeGif(broken(image + 12, 0xff)), /The GIF is broken/, 'a code that is not there yet');
  assert.throws(() => decodeGif(broken(10, 0)), /The GIF has no colours|broken/);
  assert.throws(() => decodeGif(broken(7, 0xff)), /The GIF is too large/);
});

test('GIF: a frame larger than the picture shows its part, and one that is far too large is refused at once', () => {
  const palette = [RED, GREEN];
  const gif = makeGif({ width: 3, height: 2, palette, frames: [{ indices: Array(6).fill(0) }, { left: 1, top: 1, w: 4, h: 3, indices: Array(12).fill(1) }] });
  const { frames: [, second] } = decodeGif(gif);
  assert.deepEqual(Array.from({ length: 6 }, (_, i) => [...second.rgba.subarray(i * 4, i * 4 + 3)]), [RED, RED, RED, RED, GREEN, GREEN]);
  // 65535 x 65535: 4 GB, from a file of some 50 bytes.
  const image = gif.indexOf(0x2c);
  gif.fill(0xff, image + 5, image + 9);
  const since = performance.now();
  assert.throws(() => decodeGif(gif), /^Error: The GIF is too large\.$/);
  assert.ok(performance.now() - since < 1000);
});

test('GIF: one with too many pixels for the phone keeps one in so many frames, as long in all', () => {
  const ten = makeGif({
    width: 2, height: 1, palette: Array.from({ length: 16 }, (_, i) => [i * 8, 0, 0]),
    frames: Array.from({ length: 10 }, (_, i) => ({ indices: [i, i], delay: i + 2 })),  // 20 to 110 ms
  });
  const kept = (maxPixels) => {
    const g = decodeGif(ten, { maxPixels });
    return { every: g.every, frames: g.frames.map((f) => [f.rgba[0] / 8, f.delayMs]) };
  };
  assert.deepEqual(kept(20), { every: 1, frames: Array.from({ length: 10 }, (_, i) => [i, i * 10 + 20]) });
  assert.deepEqual(kept(18), { every: 2, frames: [[0, 50], [2, 90], [4, 130], [6, 170], [8, 210]] });
  assert.deepEqual(kept(10), { every: 2, frames: [[0, 50], [2, 90], [4, 130], [6, 170], [8, 210]] });
  assert.deepEqual(kept(8), { every: 4, frames: [[0, 140], [4, 300], [8, 210]] });
  assert.equal(decodeGif(ten, { maxPixels: 8, maxMs: 200 }).frames.reduce((a, f) => a + f.delayMs, 0), 200, 'stops at the same moment');

  const many = makeGif({ width: 1, height: 1, palette: [RED, GREEN], frames: Array.from({ length: 1001 }, () => ({ indices: [1], delay: 2 })) });
  const g = decodeGif(many);
  assert.deepEqual([g.every, g.frames.length, g.frames[0].delayMs, g.frames[500].delayMs], [2, 501, 40, 20]);
});

// ---- making the animation -------------------------------------------------------------

test('the screen it is made for', () => {
  assert.deepEqual(screenOf({ width: 466, height: 466, round: true, rotation: 1 }), { w: 466, h: 466, round: true });
  assert.deepEqual(screenOf({ width: 368, height: 448, round: false, rotation: 1 }), { w: 448, h: 368, round: false });
  assert.deepEqual(screenOf(null), { w: 466, h: 466, round: true });
});

test('GIF timing to frames of equal length', () => {
  assert.deepEqual(retime([1000]), { frameMs: MAX_FRAME_MS, picks: [0] });
  assert.deepEqual(retime([100, 100, 300]), { frameMs: 100, picks: [0, 1, 2, 2, 2] });
  const long = retime(Array(400).fill(50));
  assert.equal(long.frameMs, 50);
  assert.equal(long.picks.length, 100, 'at most 5 s');
  assert.ok(retime(Array(100).fill(10)).picks.every((p, i, a) => i === 0 || p >= a[i - 1]));
  assert.ok(retime(Array(300).fill(20)).picks.length <= 255);
});

test('placing the picture on the round screen', () => {
  const whole = placement(100, 100, 466, 466, 'whole', true);
  assert.ok(Math.abs(whole.w - 466 / Math.SQRT2) < 0.01, 'the square fits inside the circle');
  assert.deepEqual(placement(200, 100, 466, 466, 'larger', true).w, 466);
  const fill = placement(200, 100, 466, 466, 'fill', true);
  assert.equal(fill.h, 466);
  assert.equal(fill.x, -233);
  assert.equal(placement(100, 100, 400, 300, 'whole', false).h, 300, 'whole = larger on a rectangle');
});

test('scaling: nearest pixel up, average down, see-through is black', () => {
  const rgba = new Uint8ClampedArray([255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 0]);
  const up = fitFrame(rgba, 2, 2, 4, 4, placement(2, 2, 4, 4, 'larger', false));
  assert.deepEqual(Array.from(up), [
    0xf800, 0xf800, 0x07e0, 0x07e0, 0xf800, 0xf800, 0x07e0, 0x07e0,
    0x001f, 0x001f, 0, 0, 0x001f, 0x001f, 0, 0,
  ]);
  const four = new Uint8ClampedArray(16 * 4);
  for (let i = 0; i < 16; i++) four.set(i % 2 ? [200, 100, 0, 255] : [0, 100, 200, 255], i * 4);
  const down = fitFrame(four, 4, 4, 2, 2, placement(4, 4, 2, 2, 'larger', false));
  assert.deepEqual(Array.from(down), Array(4).fill(rgb565(100, 100, 100)));
  const margin = fitFrame(rgba, 2, 2, 4, 2, placement(2, 2, 4, 2, 'larger', false));
  assert.deepEqual(Array.from(margin).filter((_, i) => i % 4 === 0), [0, 0], 'black beside it');
});

test('colours: at most 256, black stays black', () => {
  const few = [Uint16Array.from([0, 1, 2, 3])];
  assert.equal(reduceColors(few), few, 'nothing to do');
  const many = Uint16Array.from({ length: 4000 }, (_, i) => (i % 2 ? 0 : rgb565((i * 7) & 255, (i * 13) & 255, (i * 29) & 255)));
  const [out] = reduceColors([many]);
  assert.ok(new Set(out).size <= 256);
  many.forEach((c, i) => { if (c === 0) assert.equal(out[i], 0); });
  const err = many.reduce((sum, c, i) => {
    const a = [c >> 11, (c >> 5) & 63, c & 31];
    const b = [out[i] >> 11, (out[i] >> 5) & 63, out[i] & 31];
    return sum + Math.abs(a[0] - b[0]) + Math.abs(a[1] - b[1]) / 2 + Math.abs(a[2] - b[2]);
  }, 0) / many.length;
  assert.ok(err < 3, `close to the original (${err.toFixed(2)})`);
});

test('a picture becomes an animation the dashboard plays', () => {
  const w = 300;
  const h = 200;
  const rgba = new Uint8ClampedArray(w * h * 4);
  for (let i = 0; i < w * h; i++) rgba.set([i % w, (i / w) | 0, 128, 255], i * 4);  // a smooth gradient
  const built = buildStartupAnimation({ width: w, height: h, frames: [{ rgba, delayMs: 1000 }] }, { fit: 'larger' });
  assert.equal(built.scale, 1, 'sharp: one pixel per screen pixel');
  assert.deepEqual([built.width, built.height, built.frameCount], [466, 466, 1]);
  const a = decodeAnimation(built.bytes);
  assert.deepEqual([a.width, a.height, a.frameCount], [466, 466, 1]);
  assert.equal(a.frame(0)[0], 0, 'black above the picture');
});

// `count` frames of `side` x `side` without two pixels alike next to each other: the worst there is.
function noisyFrames(count, side) {
  let seed = 3;
  const noise = () => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) >> 16 & 255;
  return Array.from({ length: count }, () => {
    const rgba = new Uint8ClampedArray(side * side * 4);
    for (let i = 0; i < rgba.length; i += 4) rgba.set([noise(), noise(), noise(), 255], i);
    return { rgba, delayMs: 100 };
  });
}

test('a busy animation gets less sharp until it fits; too large is refused', () => {
  const source = { width: 120, height: 120, frames: noisyFrames(6, 120) };
  const built = buildStartupAnimation(source, { fit: 'larger', maxBytes: 200 * 1024 });
  assert.ok(built.scale > 1, `scale ${built.scale}`);
  assert.ok(built.bytes.length <= 200 * 1024);
  assert.equal(built.frameCount, 6);
  assert.equal(built.frameMs, 100);
  assert.equal(built.every, 1);
  assert.throws(() => buildStartupAnimation(source, { maxBytes: 10 * 1024 }), /too large/);
});

test('an animation that does not fit at the lowest sharpness keeps fewer frames', () => {
  const source = { width: 120, height: 120, frames: noisyFrames(6, 120) };  // up to 27 KB a frame at scale 4
  const built = buildStartupAnimation(source, { fit: 'fill', maxBytes: 100 * 1024 });
  assert.deepEqual([built.scale, built.every, built.frameCount, built.frameMs], [4, 2, 3, 200], 'as long as it was');
  assert.ok(built.bytes.length <= 100 * 1024);
  const all = decodeAnimation(buildStartupAnimation(source, { fit: 'fill', maxBytes: 200 * 1024, maxMs: 600 }).bytes);
  const some = decodeAnimation(built.bytes);
  assert.deepEqual([all.frameCount, some.frameCount], [6, 3]);
  for (let i = 0; i < 3; i++) assert.deepEqual(some.frame(i), all.frame(i * 2));
  assert.equal(buildStartupAnimation({ ...source, every: 2 }, { fit: 'fill', maxBytes: 100 * 1024 }).every, 4, 'with what the reader left out');
  // Never a single frame: that would be a still picture.
  assert.throws(() => buildStartupAnimation(source, { fit: 'fill', maxBytes: 40 * 1024 }), /too large/);
});

test('the longest and busiest GIF fits on the dashboard', () => {
  const four = noisyFrames(4, 117);
  const source = { width: 117, height: 117, frames: Array.from({ length: 255 }, (_, i) => ({ ...four[i % 4], delayMs: 70 })) };
  const built = buildStartupAnimation(source, { fit: 'fill', maxMs: 20000 });
  assert.ok(built.bytes.length <= MAX_UPLOAD_BYTES);
  assert.deepEqual([built.scale, built.every, built.frameCount, built.frameMs], [4, 4, 64, 280]);
});
