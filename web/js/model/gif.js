// Reads a GIF (also an animated one) into whole frames, as a browser shows it: each frame
// drawn over the previous ones, with transparency and the three ways to clear a frame
// ("disposal"). No browser API needed, so phones without ImageDecoder work too, and node
// can test it (test/js/startup_upload.test.mjs).

export const MAX_GIF_SIDE = 4096;
export const MAX_GIF_FRAMES = 1000;
export const MAX_GIF_PIXELS = 64e6;  // all frames kept together: about 256 MB of RGBA at most

export const MAX_GIF_WORK = 1e9;     // pixels read and kept in all: a small file can say that it has 1000 frames of 4096 x 4096

// bytes: the file. Returns { width, height, frames: [{ rgba, delayMs }], every }, where rgba is a
// Uint8ClampedArray of width * height * 4 (alpha 0 where nothing was drawn). A GIF with more
// pixels than `maxPixels` keeps one in `every` frames (1: all), each shown that much longer.
// Stops once the frames so far last `maxMs`. Throws on a file that is not a GIF, is broken or
// is too large.
export function decodeGif(bytes, { maxMs = Infinity, maxPixels = MAX_GIF_PIXELS, maxWork = MAX_GIF_WORK } = {}) {
  const data = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  let at = 0;
  const need = (n) => {
    if (at + n > data.length) throw new Error('The GIF is cut off.');
  };
  const u8 = () => {
    need(1);
    return data[at++];
  };
  const u16 = () => {
    need(2);
    const v = data[at] | (data[at + 1] << 8);
    at += 2;
    return v;
  };
  const table = (size) => {
    need(size * 3);
    const t = data.subarray(at, at + size * 3);
    at += size * 3;
    return t;
  };
  const subBlocks = () => {  // the data of a chain of sub-blocks, joined
    const parts = [];
    let total = 0;
    for (;;) {
      const n = u8();
      if (n === 0) break;
      need(n);
      parts.push(data.subarray(at, at + n));
      total += n;
      at += n;
    }
    const out = new Uint8Array(total);
    let o = 0;
    for (const p of parts) {
      out.set(p, o);
      o += p.length;
    }
    return out;
  };

  const sig = data.length >= 6 ? String.fromCharCode(...data.subarray(0, 6)) : '';
  if (sig !== 'GIF87a' && sig !== 'GIF89a') throw new Error('This is not a GIF.');
  need(13);
  at = 6;
  const width = u16();
  const height = u16();
  const flags = u8();
  u8();  // background colour: browsers show transparent there, and so do we
  u8();  // aspect ratio
  if (!width || !height || width > MAX_GIF_SIDE || height > MAX_GIF_SIDE) throw new Error('The GIF is too large.');
  const globalTable = flags & 0x80 ? table(2 << (flags & 7)) : null;

  const canvas = new Uint8ClampedArray(width * height * 4);
  const maxFrames = Math.max(1, Math.min(MAX_GIF_FRAMES, Math.floor(maxPixels / (width * height))));
  let frames = [];
  let every = 1;
  let count = 0;  // frames read
  let work = 0;   // see MAX_GIF_WORK
  let control = { disposal: 0, delay: 0, transparent: -1 };
  let dispose = null;  // what to do before the next frame
  let lasts = 0;       // ms, the frames so far

  for (;;) {
    const kind = u8();
    if (kind === 0x3b) break;  // trailer
    if (kind === 0x21) {
      const label = u8();
      const block = subBlocks();
      if (label === 0xf9 && block.length >= 4) {
        control = {
          disposal: (block[0] >> 2) & 7,
          delay: block[1] | (block[2] << 8),
          transparent: block[0] & 1 ? block[3] : -1,
        };
      }
      continue;
    }
    if (kind !== 0x2c) throw new Error('The GIF is broken.');
    const left = u16();
    const top = u16();
    const w = u16();
    const h = u16();
    if (w > MAX_GIF_SIDE || h > MAX_GIF_SIDE) throw new Error('The GIF is too large.');
    const f = u8();
    const colors = f & 0x80 ? table(2 << (f & 7)) : globalTable;
    if (!colors) throw new Error('The GIF has no colours.');
    const minCode = u8();
    if (minCode < 2 || minCode > 11) throw new Error('The GIF is broken.');
    work += w * h + width * height;
    if (work > maxWork) throw new Error('This GIF is too large: it has too many frames for its size. Make it smaller first; the screen itself is 466 pixels wide.');
    const indices = lzw(subBlocks(), minCode, w * h);

    if (dispose) dispose();
    dispose = null;
    if (control.disposal === 3) {
      const saved = canvas.slice();
      dispose = () => canvas.set(saved);
    } else if (control.disposal === 2) {
      dispose = () => {
        for (let y = Math.max(0, top); y < Math.min(height, top + h); y++) {
          canvas.fill(0, (y * width + Math.max(0, left)) * 4, (y * width + Math.min(width, left + w)) * 4);
        }
      };
    }
    const rows = f & 0x40 ? interlacedRows(h) : null;
    const seen = Math.min(w, width - left);  // a frame can be larger than the picture
    for (let r = 0; r < h; r++) {
      const y = top + (rows ? rows[r] : r);
      if (y >= height) continue;
      for (let x = 0; x < seen; x++) {
        const cx = left + x;
        const ix = indices[r * w + x];
        if (ix === control.transparent || ix * 3 + 2 >= colors.length) continue;
        const o = (y * width + cx) * 4;
        canvas[o] = colors[ix * 3];
        canvas[o + 1] = colors[ix * 3 + 1];
        canvas[o + 2] = colors[ix * 3 + 2];
        canvas[o + 3] = 255;
      }
    }
    // As browsers do: a delay under 20 ms plays as 100 ms.
    const delayMs = control.delay >= 2 ? control.delay * 10 : 100;
    if (count++ % every === 0) frames.push({ rgba: canvas.slice(), delayMs });
    else frames[frames.length - 1].delayMs += delayMs;
    if (frames.length > maxFrames) {
      frames = thinned(frames);
      every *= 2;
    }
    control = { disposal: 0, delay: 0, transparent: -1 };
    lasts += delayMs;
    if (lasts >= maxMs) break;  // the rest would never be shown
    if (at >= data.length) break;  // a missing trailer is common and harmless
  }
  if (!frames.length) throw new Error('The GIF has no pictures.');
  return { width, height, frames, every };
}

// Every second frame, which also stands in for the one after it.
function thinned(frames) {
  return frames.filter((_, i) => i % 2 === 0)
    .map((f, i) => ({ ...f, delayMs: f.delayMs + (frames[2 * i + 1]?.delayMs ?? 0) }));
}

// Row r of an interlaced image is drawn at y = rows[r].
function interlacedRows(h) {
  const rows = [];
  for (const [start, step] of [[0, 8], [4, 8], [2, 4], [1, 2]]) {
    for (let y = start; y < h; y += step) rows.push(y);
  }
  return rows;
}

// The GIF variant of LZW: codes of 3 to 12 bits, least significant bit first. Returns
// `count` colour indices; a stream that ends early leaves the rest 0, as browsers do.
function lzw(input, minCode, count) {
  const out = new Uint8Array(count);
  const clear = 1 << minCode;
  const end = clear + 1;
  const prefix = new Int16Array(4096);
  const suffix = new Uint8Array(4096);
  const first = new Uint8Array(4096);
  const stack = new Uint8Array(4097);
  for (let i = 0; i < clear; i++) {
    prefix[i] = -1;
    suffix[i] = i;
    first[i] = i;
  }
  let size = minCode + 1;
  let next = end + 1;
  let prev = -1;
  let bits = 0;
  let acc = 0;
  let n = 0;
  for (let i = 0; i < input.length && n < count;) {
    while (bits < size && i < input.length) {
      acc |= input[i++] << bits;
      bits += 8;
    }
    if (bits < size) break;
    const code = acc & ((1 << size) - 1);
    acc >>>= size;
    bits -= size;
    if (code === clear) {
      size = minCode + 1;
      next = end + 1;
      prev = -1;
      continue;
    }
    if (code === end) break;
    let c;
    if (code < next) {
      c = code;
    } else if (code === next && prev >= 0) {
      c = prev;  // the code being defined now: prev + first of prev
    } else {
      throw new Error('The GIF is broken.');
    }
    let sp = 0;
    if (code === next) stack[sp++] = first[prev];
    while (c >= 0) {
      stack[sp++] = suffix[c];
      c = prefix[c];
    }
    while (sp && n < count) out[n++] = stack[--sp];
    if (prev >= 0 && next < 4096) {
      prefix[next] = prev;
      suffix[next] = first[code < next ? code : prev];
      first[next] = first[prev];
      next++;
      if (next === 1 << size && size < 12) size++;
    }
    prev = code;
  }
  return out;
}
