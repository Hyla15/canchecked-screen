// Your own startup screen: reading GIFs (web/js/model/gif.js) and turning a picture into the
// animation the dashboard plays (web/js/model/startup_upload.js). The GIFs are made here by a
// small encoder, so the decoder is checked against known pixels.

import assert from 'node:assert/strict';
import { test } from 'node:test';

import { decodeAnimation, rgb565 } from '../../web/js/model/boot_anim.js';
import { decodeGif } from '../../web/js/model/gif.js';
import {
  MAX_FRAME_MS, buildStartupAnimation, fitFrame, placement, reduceColors, retime, screenOf,
} from '../../web/js/model/startup_upload.js';

// ---- a small GIF encoder -------------------------------------------------------------

function lzwEncode(indices, minCode) {
  const clear = 1 << minCode;
  const end = clear + 1;
  let size = minCode + 1;
  let next = end + 1;
  let dict = new Map();
  const out = [];
  let acc = 0;
  let bits = 0;
  const emit = (code) => {
    acc |= code << bits;
    bits += size;
    while (bits >= 8) {
      out.push(acc & 255);
      acc >>>= 8;
      bits -= 8;
    }
  };
  emit(clear);
  let prefix = indices[0];
  for (let i = 1; i < indices.length; i++) {
    const k = indices[i];
    const key = prefix * 4096 + k;
    if (dict.has(key)) {
      prefix = dict.get(key);
      continue;
    }
    emit(prefix);
    if (next < 4096) {
      dict.set(key, next++);
      if (next > 1 << size && size < 12) size++;
    } else {
      emit(clear);
      dict = new Map();
      size = minCode + 1;
      next = end + 1;
    }
    prefix = k;
  }
  emit(prefix);
  emit(end);
  if (bits > 0) out.push(acc & 255);
  return out;
}

// palette: [[r, g, b]]; frames: [{ indices, left, top, w, h, delay, transparent, disposal,
// interlace }] with indices row after row as they are shown.
function makeGif({ width, height, palette, frames, trailer = true }) {
  const out = [];
  const u16 = (v) => out.push(v & 255, v >> 8);
  out.push(...'GIF89a'.split('').map((c) => c.charCodeAt(0)));
  let bitsPer = 1;
  while (1 << bitsPer < palette.length) bitsPer++;
  u16(width);
  u16(height);
  out.push(0x80 | (bitsPer - 1), 0, 0);
  for (let i = 0; i < 1 << bitsPer; i++) out.push(...(palette[i] || [0, 0, 0]));
  for (const f of frames) {
    const fw = f.w ?? width;
    const fh = f.h ?? height;
    const t = f.transparent ?? -1;
    out.push(0x21, 0xf9, 4, ((f.disposal || 0) << 2) | (t >= 0 ? 1 : 0), (f.delay || 0) & 255, (f.delay || 0) >> 8, t >= 0 ? t : 0, 0);
    out.push(0x2c);
    u16(f.left || 0);
    u16(f.top || 0);
    u16(fw);
    u16(fh);
    out.push(f.interlace ? 0x40 : 0);
    let rows = Array.from({ length: fh }, (_, y) => y);
    if (f.interlace) {
      rows = [];
      for (const [s, step] of [[0, 8], [4, 8], [2, 4], [1, 2]]) for (let y = s; y < fh; y += step) rows.push(y);
    }
    const ordered = rows.flatMap((y) => f.indices.slice(y * fw, (y + 1) * fw));
    const minCode = Math.max(2, bitsPer);
    out.push(minCode);
    const data = lzwEncode(ordered, minCode);
    for (let i = 0; i < data.length; i += 255) {
      const part = data.slice(i, i + 255);
      out.push(part.length, ...part);
    }
    out.push(0);
  }
  if (trailer) out.push(0x3b);
  return new Uint8Array(out);
}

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

test('a busy animation gets less sharp until it fits; too large is refused', () => {
  let seed = 3;
  const noise = () => (seed = (seed * 1103515245 + 12345) & 0x7fffffff) & 255;
  const frames = Array.from({ length: 6 }, () => {
    const rgba = new Uint8ClampedArray(120 * 120 * 4);
    for (let i = 0; i < rgba.length; i += 4) rgba.set([noise(), noise(), noise(), 255], i);
    return { rgba, delayMs: 100 };
  });
  const source = { width: 120, height: 120, frames };
  const built = buildStartupAnimation(source, { fit: 'larger', maxBytes: 200 * 1024 });
  assert.ok(built.scale > 1, `scale ${built.scale}`);
  assert.ok(built.bytes.length <= 200 * 1024);
  assert.equal(built.frameCount, 6);
  assert.equal(built.frameMs, 100);
  assert.throws(() => buildStartupAnimation(source, { maxBytes: 10 * 1024 }), /too large/);
});
