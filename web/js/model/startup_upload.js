// Your own startup screen: a picture or GIF from the phone, turned into the animation format
// the dashboard plays (web/js/model/boot_anim.js) before it is uploaded. All the work is done
// here, in the browser; the dashboard only checks the file and stores it. Tested with node:
// test/js/startup_upload.test.mjs.

import { encodeAnimation, rgb565, rgbFrom565 } from './boot_anim.js';
import { SECONDS_MAX } from './startup.js';

export const MAX_UPLOAD_BYTES = 2 * 1024 * 1024;  // as the firmware (dashcore/boot_anim.h kMaxUploadedAnimBytes)
export const SCALES = [1, 2, 3, 4];               // tried in this order until the file fits
export const THINNING = [1, 2, 4, 8];             // then, at the last scale: one in so many frames
export const MIN_FRAME_MS = 20;
export const MAX_FRAME_MS = 1000;

// How the picture goes on the screen. On a round screen "whole" keeps all of it inside the
// circle; "larger" fits it in the square, so the corners of a square picture fall off;
// "fill" covers the whole screen and cuts off what sticks out.
export const FITS = [
  { value: 'whole', label: 'Whole picture' },
  { value: 'larger', label: 'Larger' },
  { value: 'fill', label: 'Fill the screen' },
];

// The screen the animation is made for, from GET /api/device (width and height are those of
// the panel; a quarter turn swaps them).
export function screenOf(device) {
  const w = device && device.width > 0 ? device.width : 466;
  const h = device && device.height > 0 ? device.height : 466;
  const turned = device && device.rotation & 1;
  return { w: turned ? h : w, h: turned ? w : h, round: !device || device.round !== false };
}

// GIF frames have their own delays; the dashboard shows every frame equally long. Picks the
// source frame for each step of frameMs (the usual delay), for at most `maxMs`; a GIF that is
// shorter loops, as it does in a browser.
export function retime(delays, maxMs = SECONDS_MAX * 1000) {
  if (delays.length <= 1) return { frameMs: MAX_FRAME_MS, picks: [0] };
  const sorted = [...delays].sort((a, b) => a - b);
  const frameMs = Math.round(Math.max(MIN_FRAME_MS, Math.min(MAX_FRAME_MS, sorted[Math.floor(sorted.length / 2)])));
  const total = delays.reduce((a, b) => a + b, 0);
  const count = Math.max(1, Math.min(255, Math.round(Math.min(total, maxMs) / frameMs)));
  const picks = [];
  let frame = 0;
  let ends = delays[0];
  for (let k = 0; k < count; k++) {
    const t = k * frameMs;
    while (t >= ends && frame < delays.length - 1) ends += delays[++frame];
    picks.push(frame);
  }
  return { frameMs, picks };
}

// Where a picture of sw x sh goes on a w x h canvas: { x, y, w, h, scale }.
export function placement(sw, sh, w, h, fit, round) {
  let scale;
  if (fit === 'fill') scale = Math.max(w / sw, h / sh);
  else if (fit === 'whole' && round) scale = Math.min(w, h) / Math.hypot(sw, sh);
  else scale = Math.min(w / sw, h / sh);
  return { x: (w - sw * scale) / 2, y: (h - sh * scale) / 2, w: sw * scale, h: sh * scale, scale };
}

// For each target pixel along one axis: the source pixels [from, to) it shows, or null
// outside the picture. Smaller: the average of what it covers; larger: the nearest pixel,
// so pixel art stays sharp.
export function spans(n, offset, scale, size) {
  const out = new Array(n).fill(null);
  for (let i = 0; i < n; i++) {
    const centre = (i + 0.5 - offset) / scale;
    if (centre < 0 || centre >= size) continue;
    if (scale >= 1) {
      const s = Math.floor(centre);
      out[i] = [s, s + 1];
    } else {
      const from = Math.max(0, Math.floor((i - offset) / scale));
      const to = Math.min(size, Math.max(from + 1, Math.floor((i + 1 - offset) / scale)));
      out[i] = [from, to];
    }
  }
  return out;
}

// One frame (RGBA, sw x sh) on a black w x h canvas as RGB565; see-through parts are black,
// like the screen around it.
export function fitFrame(rgba, sw, sh, w, h, place) {
  const out = new Uint16Array(w * h);
  const cols = spans(w, place.x, place.scale, sw);
  const rows = spans(h, place.y, place.scale, sh);
  for (let y = 0; y < h; y++) {
    const ry = rows[y];
    if (!ry) continue;
    for (let x = 0; x < w; x++) {
      const rx = cols[x];
      if (!rx) continue;
      let r = 0;
      let g = 0;
      let b = 0;
      let n = 0;
      for (let sy = ry[0]; sy < ry[1]; sy++) {
        for (let sx = rx[0]; sx < rx[1]; sx++) {
          const o = (sy * sw + sx) * 4;
          const a = rgba[o + 3];
          r += rgba[o] * a;
          g += rgba[o + 1] * a;
          b += rgba[o + 2] * a;
          n++;
        }
      }
      const k = n * 255;
      out[y * w + x] = rgb565(Math.round(r / k), Math.round(g / k), Math.round(b / k));
    }
  }
  return out;
}

// At most `target` colours for `items` ({ v: [channels, 0..255], n: how often }). Median cut: the box of
// colours with the widest spread is split at its middle until there are enough; returns the average of each.
export function medianCut(items, target) {
  const channels = items[0].v.length;
  const spread = (box) => {
    let best = { ch: 0, range: -1 };
    for (let ch = 0; ch < channels; ch++) {
      let lo = 255;
      let hi = 0;
      for (const e of box) {
        if (e.v[ch] < lo) lo = e.v[ch];
        if (e.v[ch] > hi) hi = e.v[ch];
      }
      if (hi - lo > best.range) best = { ch, range: hi - lo };
    }
    return best;
  };
  const boxes = [{ items: [...items], ...spread(items), weight: items.reduce((a, e) => a + e.n, 0) }];
  while (boxes.length < target) {
    let pick = -1;
    let score = 0;
    boxes.forEach((box, i) => {
      const s = box.items.length > 1 ? box.range * Math.sqrt(box.weight) : 0;
      if (s > score) {
        score = s;
        pick = i;
      }
    });
    if (pick < 0) break;
    const box = boxes[pick];
    box.items.sort((a, b) => a.v[box.ch] - b.v[box.ch]);
    let half = 0;
    let cut = 1;
    for (let i = 0; i < box.items.length - 1; i++) {
      half += box.items[i].n;
      cut = i + 1;
      if (half * 2 >= box.weight) break;
    }
    const parts = [box.items.slice(0, cut), box.items.slice(cut)].map((part) => ({
      items: part, ...spread(part), weight: part.reduce((a, e) => a + e.n, 0),
    }));
    boxes.splice(pick, 1, ...parts);
  }
  return boxes.map(({ items: inBox, weight }) => {
    const sum = new Array(channels).fill(0);
    for (const e of inBox) for (let ch = 0; ch < channels; ch++) sum[ch] += e.v[ch] * e.n;
    return sum.map((s) => Math.round(s / weight));
  });
}

// The one of `palette` that is closest to `v`.
export function nearestColor(palette, v) {
  let best = 0;
  let dist = Infinity;
  palette.forEach((p, i) => {
    let d = 0;
    for (let ch = 0; ch < v.length; ch++) d += (p[ch] - v[ch]) ** 2;
    if (d < dist) {
      dist = d;
      best = i;
    }
  });
  return best;
}

// At most `max` colours over all frames (the file has one palette of 256); every colour becomes the
// nearest of medianCut(). Black stays exactly black (the screen around the picture), so it gets an entry
// of its own.
export function reduceColors(frames, max = 256) {
  const counts = new Map();
  for (const f of frames) for (const c of f) counts.set(c, (counts.get(c) || 0) + 1);
  if (counts.size <= max) return frames;
  const hasBlack = counts.has(0);
  const colors = [];
  for (const [c, n] of counts) if (c !== 0) colors.push({ n, v: rgbFrom565(c) });
  const palette = medianCut(colors, max - (hasBlack ? 1 : 0));
  if (hasBlack) palette.push([0, 0, 0]);
  const map = new Map();
  for (const c of counts.keys()) map.set(c, rgb565(...palette[nearestColor(palette, rgbFrom565(c))]));
  return frames.map((f) => f.map((c) => map.get(c)));
}

// source: { width, height, frames: [{ rgba, delayMs }], every } (a GIF from model/gif.js, or one
// picture); `maxMs`: how long a GIF may run before it loops (page backgrounds: longer than the
// startup screen). Returns { bytes, width, height, scale, frameCount, frameMs, every }: the
// sharpest version (scale 1 is one pixel per screen pixel) that fits in `maxBytes`. A GIF that
// is still too large then keeps one in `every` frames, each shown that much longer. Throws when
// even that is too large.
export function buildStartupAnimation(source, {
  fit = 'whole', screen = screenOf(null), maxBytes = MAX_UPLOAD_BYTES, maxMs = SECONDS_MAX * 1000,
} = {}) {
  const { frameMs, picks } = retime(source.frames.map((f) => f.delayMs), maxMs);
  for (const scale of SCALES) {
    const w = Math.floor(screen.w / scale);
    const h = Math.floor(screen.h / scale);
    const place = placement(source.width, source.height, w, h, fit, screen.round);
    const done = new Map();
    const frames = picks.map((i) => {
      if (!done.has(i)) done.set(i, fitFrame(source.frames[i].rgba, source.width, source.height, w, h, place));
      return done.get(i);
    });
    const reduced = reduceColors(frames);
    for (const step of scale === SCALES[SCALES.length - 1] ? THINNING : [1]) {
      const kept = reduced.filter((_, i) => i % step === 0);
      if (step > 1 && kept.length < 2) break;  // a GIF has to move
      const bytes = encodeAnimation({ width: w, height: h, frameMs: frameMs * step, frames: kept }, maxBytes);
      if (bytes) {
        return {
          bytes, width: w, height: h, scale, frameCount: kept.length, frameMs: frameMs * step, every: (source.every || 1) * step,
        };
      }
    }
  }
  throw new Error('This is too large for the dashboard, even at a lower sharpness. Use a shorter GIF or a simpler picture.');
}
