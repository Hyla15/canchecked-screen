// Startup animation files, as the firmware plays them (lib/dashcore/boot_anim; tested with
// node: test/js/boot_anim.test.mjs). The built-in animals are made by tools/make_boot_animals.mjs.
//
// Format "DBA1", little-endian:
//   0  "DBA1"
//   4  u16 width, u16 height, u16 frame count, u16 ms per frame, u16 palette size (1..256), u16 flags
//   16 the palette: palette size x u16 RGB565
//   then frame count + 1 x u32: where each frame starts (from the start of the file); the last
//   one is the end of the last frame
//   with SEE_THROUGH in the flags: palette size x u8, how much of each colour is seen (0: none of it,
//   255: all). Older firmware does not look at the flags and shows such a file in its colours.
//   then every frame: runs of (count 1..255, palette index), row after row; a run may go on
//   into the next row.

export const MAGIC = 'DBA1';
export const HEADER_BYTES = 16;
export const MAX_SIDE = 1024;
export const MAX_FRAMES = 255;
export const MAX_PALETTE = 256;
export const SEE_THROUGH = 1;

export function rgb565(r, g, b) {
  return ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3);
}

// RGB565 back to 8-bit channels, the low bits filled from the high ones.
export function rgbFrom565(c) {
  const r = (c >> 11) & 31;
  const g = (c >> 5) & 63;
  const b = c & 31;
  return [(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)];
}

// frames: arrays of width * height RGB565 values. One that is not all seen has how much of it is not
// (1..255) above its 16 bits. Returns the file as a Uint8Array, or null as
// soon as it is sure to be larger than `maxBytes`: a noisy GIF would take a gigabyte to finish.
export function encodeAnimation({ width, height, frameMs, frames }, maxBytes = Infinity) {
  if (!(width >= 1 && width <= MAX_SIDE && height >= 1 && height <= MAX_SIDE)) throw new Error('bad size');
  if (!(frames.length >= 1 && frames.length <= MAX_FRAMES)) throw new Error('bad frame count');
  if (!(frameMs >= 1 && frameMs <= 65535)) throw new Error('bad frame time');
  const palette = [];
  const index = new Map();
  const runs = [];
  let size = HEADER_BYTES + (frames.length + 1) * 4;  // the palette comes with the last frame
  for (const frame of frames) {
    if (frame.length !== width * height) throw new Error('frame has the wrong number of pixels');
    const bytes = [];
    let prev = -1;
    let count = 0;
    for (const c of frame) {
      if (!index.has(c)) {
        if (palette.length === MAX_PALETTE) throw new Error('more than 256 colours');
        index.set(c, palette.length);
        palette.push(c);
      }
      const ix = index.get(c);
      if (ix === prev && count < 255) {
        count++;
      } else {
        if (count) bytes.push(count, prev);
        prev = ix;
        count = 1;
      }
    }
    bytes.push(count, prev);
    size += bytes.length;
    if (size > maxBytes) return null;
    runs.push(bytes);
  }
  const seeThrough = palette.some((c) => c > 0xffff);
  size += palette.length * (seeThrough ? 3 : 2);
  if (size > maxBytes) return null;
  const tableAt = HEADER_BYTES + palette.length * 2;
  const seenAt = tableAt + (frames.length + 1) * 4;
  const dataAt = seenAt + (seeThrough ? palette.length : 0);
  const out = new Uint8Array(size);
  const view = new DataView(out.buffer);
  for (let i = 0; i < 4; i++) out[i] = MAGIC.charCodeAt(i);
  [width, height, frames.length, frameMs, palette.length, seeThrough ? SEE_THROUGH : 0].forEach((v, i) => view.setUint16(4 + i * 2, v, true));
  palette.forEach((c, i) => view.setUint16(HEADER_BYTES + i * 2, c & 0xffff, true));
  if (seeThrough) palette.forEach((c, i) => { out[seenAt + i] = 255 - (c >>> 16); });
  let at = dataAt;
  runs.forEach((r, i) => {
    view.setUint32(tableAt + i * 4, at, true);
    out.set(r, at);
    at += r.length;
  });
  view.setUint32(tableAt + frames.length * 4, at, true);
  return out;
}

// A file of the first frame only, as the dashboard answers GET /api/background/<id>?first=1
// (dashcore/boot_anim.h bootAnimFirstFrameHead): the header with one frame, the palette, the tables
// with one frame, and the first frame's bytes as they are. For the mock server.
export function firstFrameFile(bytes) {
  const data = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  const { seen } = decodeAnimation(data);  // throws on a broken file
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  const tableAt = HEADER_BYTES + view.getUint16(12, true) * 2;
  const from = view.getUint32(tableAt, true);
  const to = view.getUint32(tableAt + 4, true);
  const at = tableAt + 8 + (seen ? seen.length : 0);
  const out = new Uint8Array(at + (to - from));
  out.set(data.subarray(0, tableAt));
  const v = new DataView(out.buffer);
  v.setUint16(8, 1, true);
  v.setUint32(tableAt, at, true);
  v.setUint32(tableAt + 4, out.length, true);
  if (seen) out.set(seen, tableAt + 8);
  out.set(data.subarray(from, to), at);
  return out;
}

// Checks a file as the firmware does. Returns { width, height, frameCount, frameMs, palette, seen,
// frame(i), rgba(i) }: frame(i) gives a Uint16Array of RGB565 pixels, rgba(i) the same as a canvas takes them,
// see-through where the file is; `seen` is how much of each colour of the palette is seen, or null when it
// is all of all. Throws on a broken file.
export function decodeAnimation(bytes) {
  const data = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  const view = new DataView(data.buffer, data.byteOffset, data.byteLength);
  if (data.length < HEADER_BYTES || String.fromCharCode(...data.subarray(0, 4)) !== MAGIC) {
    throw new Error('not a startup animation');
  }
  const [width, height, frameCount, frameMs, paletteCount, flags] = [0, 1, 2, 3, 4, 5].map((i) => view.getUint16(4 + i * 2, true));
  if (!width || !height || width > MAX_SIDE || height > MAX_SIDE) throw new Error('bad size');
  if (!frameCount || frameCount > MAX_FRAMES || !frameMs) throw new Error('bad frames');
  if (!paletteCount || paletteCount > MAX_PALETTE) throw new Error('bad palette');
  const tableAt = HEADER_BYTES + paletteCount * 2;
  const seenAt = tableAt + (frameCount + 1) * 4;
  const dataAt = seenAt + (flags & SEE_THROUGH ? paletteCount : 0);
  if (data.length < dataAt) throw new Error('file too short');
  const palette = Array.from({ length: paletteCount }, (_, i) => view.getUint16(HEADER_BYTES + i * 2, true));
  const offsets = Array.from({ length: frameCount + 1 }, (_, i) => view.getUint32(tableAt + i * 4, true));
  offsets.forEach((o, i) => {
    if (o < dataAt || o > data.length || (i && o < offsets[i - 1])) throw new Error('bad frame table');
  });
  const seen = dataAt > seenAt ? data.slice(seenAt, dataAt) : null;
  // Calls run(color, from, to) for the pixels of each run of frame `i`.
  const runs = (i, run) => {
    if (!(i >= 0 && i < frameCount)) throw new Error('no such frame');
    const total = width * height;
    let n = 0;
    for (let at = offsets[i]; at < offsets[i + 1]; at += 2) {
      const count = data[at];
      const ix = data[at + 1];
      if (at + 1 >= offsets[i + 1] || !count || ix >= paletteCount || n + count > total) throw new Error('bad frame data');
      run(ix, n, n + count);
      n += count;
    }
    if (n !== total) throw new Error('frame too short');
  };
  const frame = (i) => {
    const px = new Uint16Array(width * height);
    runs(i, (ix, from, to) => px.fill(palette[ix], from, to));
    return px;
  };
  const rgba = (i) => {
    const px = new Uint8ClampedArray(width * height * 4);
    const colors = palette.map((c, ix) => [...rgbFrom565(c), seen ? seen[ix] : 255]);
    runs(i, (ix, from, to) => { for (let n = from; n < to; n++) px.set(colors[ix], n * 4); });
    return px;
  };
  return { width, height, frameCount, frameMs, palette, seen, frame, rgba };
}
