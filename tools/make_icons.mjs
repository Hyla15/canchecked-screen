// Makes the icons for a page of your own as the screen has them: a mask per icon of
// web/js/model/item_icons.js, as the frames of one animation file (format DBA1, see
// web/js/model/boot_anim.js), in the order of dash::ItemIcon.
//
//   node tools/make_icons.mjs              writes assets/icons/icons.anim
//   node tools/make_icons.mjs --sheet=DIR  also writes DIR/icons.png, all of them side by side
//
// The firmware embeds the file (tools/embed_assets.py) and gives the icons their size and soft edges
// itself. Run this again after changing an icon, and commit the result.

import { mkdir, writeFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';

import { encodeAnimation } from '../web/js/model/boot_anim.js';
import { ICONS, ICON_SIDE } from '../web/js/model/item_icons.js';
import { isMain, root } from './cli.mjs';
import { encodePng } from './png.mjs';

export const SIDE = 128;  // pixels: two for one of the drawing

const fromLine = (x, y, [ax, ay], [bx, by]) => {
  const dx = bx - ax;
  const dy = by - ay;
  const t = dx || dy ? Math.max(0, Math.min(1, ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy))) : 0;
  return Math.hypot(x - ax - t * dx, y - ay - t * dy);
};

// Whether (x, y) lies in an area: an odd number of its sides is to the right of it.
function inside(x, y, points) {
  let odd = false;
  points.forEach(([ax, ay], i) => {
    const [bx, by] = points[(i + 1) % points.length];
    if ((ay > y) !== (by > y) && x < ax + ((y - ay) * (bx - ax)) / (by - ay)) odd = !odd;
  });
  return odd;
}

function covers(shape, x, y) {
  if (shape.dot) return Math.hypot(x - shape.dot[0], y - shape.dot[1]) <= shape.dot[2];
  if (shape.fill) return inside(x, y, shape.fill);
  const ends = shape.close ? [...shape.line, shape.line[0]] : shape.line;
  return ends.slice(1).some((p, i) => fromLine(x, y, ends[i], p) <= shape.w / 2);
}

// The mask of an icon: SIDE x SIDE pixels, 0 or white.
export function drawIcon({ shapes }) {
  const px = new Uint16Array(SIDE * SIDE);
  const at = (i) => ((i + 0.5) * ICON_SIDE) / SIDE;
  for (let y = 0; y < SIDE; y++) {
    for (let x = 0; x < SIDE; x++) {
      if (shapes.some((s) => covers(s, at(x), at(y)))) px[y * SIDE + x] = 0xffff;
    }
  }
  return px;
}

// The first pixel is always 0, so that is the first colour of the file.
export const makeIcons = () => encodeAnimation({ width: SIDE, height: SIDE, frameMs: 1000, frames: Object.values(ICONS).map(drawIcon) });

if (isMain(import.meta.url)) {
  const file = join(root, 'assets/icons/icons.anim');
  const bytes = makeIcons();
  await mkdir(dirname(file), { recursive: true });
  await writeFile(file, bytes);
  console.log(`wrote ${file}: ${bytes.length} bytes`);
  const sheet = process.argv.find((a) => a.startsWith('--sheet='));
  if (sheet) {
    const icons = Object.values(ICONS).map(drawIcon);
    const w = SIDE * icons.length;
    const rgba = new Uint8Array(w * SIDE * 4);
    icons.forEach((px, i) => px.forEach((c, n) => {
      const at = (Math.floor(n / SIDE) * w + i * SIDE + (n % SIDE)) * 4;
      rgba.set(c ? [255, 255, 255, 255] : [0, 0, 0, 255], at);
    }));
    await writeFile(join(sheet.slice(8), 'icons.png'), encodePng(w, SIDE, rgba));
  }
}
