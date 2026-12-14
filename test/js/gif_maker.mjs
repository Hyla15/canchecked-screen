// A small GIF encoder for the tests: the GIFs are made here, so the decoder (web/js/model/gif.js)
// is checked against known pixels. Used by startup_upload.test.mjs and background.test.mjs.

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
export function makeGif({ width, height, palette, frames, trailer = true }) {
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
