// A picture from the phone for a place on a page of your own (item type "picture"): made as large as that
// place, in the dashboard's file format (boot_anim.js), and see-through where the picture is. Tested with
// node: test/js/item_art.test.mjs.

import { encodeAnimation, rgb565 } from './boot_anim.js';
import { fitInside } from './item_art.js';
import { MAX_UPLOAD_BYTES, medianCut, nearestColor, spans } from './startup_upload.js';

const LEVELS = 16;  // of how much is seen: enough for a soft edge, and few colours

// A picture (RGBA) in a size of w x h, not larger than it is: [r, g, b, a] per pixel, each colour already
// times how much of it is seen, so that a see-through pixel gives no colour to the one beside it.
function shrink(rgba, sw, sh, w, h) {
  const cols = spans(w, 0, w / sw, sw);
  const rows = spans(h, 0, h / sh, sh);
  const out = [];
  for (const [y0, y1] of rows) {
    for (const [x0, x1] of cols) {
      const sum = [0, 0, 0, 0];
      for (let y = y0; y < y1; y++) {
        for (let x = x0; x < x1; x++) {
          const o = (y * sw + x) * 4;
          const a = rgba[o + 3];
          for (let ch = 0; ch < 3; ch++) sum[ch] += (rgba[o + ch] * a) / 255;
          sum[3] += a;
        }
      }
      const n = (y1 - y0) * (x1 - x0);
      out.push(sum.map((v) => v / n));
    }
  }
  return out;
}

// A pixel as encodeAnimation() takes it. All that is not seen is the same black.
function packed([r, g, b, a]) {
  const seen = Math.round((Math.round((a * LEVELS) / 255) * 255) / LEVELS);
  if (!seen) return 255 * 0x10000;
  const full = (v) => Math.min(255, Math.round((v * 255) / a));
  return (255 - seen) * 0x10000 + rgb565(full(r), full(g), full(b));
}

// `source`: { width, height, frames: [{ rgba }] }, of which the first frame counts; `place`: { w, h } in screen pixels.
// Returns { bytes, width, height, seeThrough }.
export function buildItemPicture(source, place) {
  const fit = fitInside({ x: 0, y: 0, w: place.w, h: place.h }, source.width, source.height);
  const small = fit.w > source.width || fit.h > source.height;  // the screen enlarges it, as sharp as it is
  const w = small ? source.width : fit.w;
  const h = small ? source.height : fit.h;
  const px = shrink(source.frames[0].rgba, source.width, source.height, w, h);
  let frame = Uint32Array.from(px, packed);
  const counts = new Map();
  frame.forEach((c, i) => {
    const known = counts.get(c);
    if (known) known.n++;
    else counts.set(c, { n: 1, v: px[i] });
  });
  if (counts.size > 256) {
    const nothing = packed([0, 0, 0, 0]);
    const palette = medianCut([...counts].filter(([c]) => c !== nothing).map(([, e]) => e), 255);
    const map = new Map([...counts].map(([c, e]) => [c, c === nothing ? c : packed(palette[nearestColor(palette, e.v)])]));
    frame = frame.map((c) => map.get(c));
  }
  const bytes = encodeAnimation({ width: w, height: h, frameMs: 1000, frames: [frame] }, MAX_UPLOAD_BYTES);
  return { bytes, width: w, height: h, seeThrough: frame.some((c) => c > 0xffff) };
}
