// Makes the built-in startup animation: a pixel-art raccoon that spins on a turntable and
// bobs along. The raccoon is a handful of ellipsoids, ray-cast from a camera slightly above
// it with the light fixed in the room, so its front, side and ringed tail come round as it
// turns. Shading is posterized to three tones and the edges get a dark outline, which gives
// the pixel-art look when the firmware shows it three times enlarged.
//
//   node tools/make_boot_raccoon.mjs    writes assets/boot/raccoon.anim
//
// The firmware embeds that file (tools/embed_assets.py); run this again only to change the
// raccoon, and commit the result.

import { mkdir, writeFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

import { decodeAnimation, encodeAnimation, rgb565 } from '../web/js/model/boot_anim.js';

export const SIZE = 120;     // pixels per side; the firmware enlarges it 3x on the 466 px screen
export const FRAMES = 24;    // one full turn
export const FRAME_MS = 62;  // a turn in about 1.5 s

const ELEVATION = (14 * Math.PI) / 180;
const VIEW = 2.55;           // world units across the picture
const CENTER_Y = 0.8;
const COLORS = {
  fur: [146, 148, 158], light: [198, 200, 208], white: [236, 236, 240], dark: [50, 50, 60],
  black: [16, 16, 20], disc: [64, 52, 92], disc2: [112, 92, 158],
};
const OUTLINE = [34, 34, 46];

function parts(bob, arm) {
  const list = [];
  const add = (c, r, color, kind = color) => list.push({ c, r, color, kind });
  add([0, 0.56 + bob, 0], [0.42, 0.54, 0.36], 'fur', 'body');
  add([0, 0.5 + bob, 0.14], [0.3, 0.4, 0.25], 'light');
  add([0, 1.24 + bob, 0.04], [0.42, 0.35, 0.37], 'fur', 'head');
  add([0, 1.15 + bob, 0.33], [0.17, 0.12, 0.15], 'white');
  add([0, 1.19 + bob, 0.47], [0.06, 0.045, 0.04], 'black', 'nose');
  for (const s of [-1, 1]) {
    add([s * 0.15, 1.28 + bob, 0.32], [0.06, 0.065, 0.04], 'black', 'eye');
    add([s * 0.27, 1.55 + bob, -0.02], [0.12, 0.14, 0.06], 'fur', 'ear');
    add([s * 0.37, 0.74 + bob + s * arm, 0.16], [0.1, 0.22, 0.1], 'fur');
    add([s * 0.33, 0.52 + bob + s * arm, 0.27], [0.09, 0.08, 0.09], 'dark');
    add([s * 0.2, 0.06, 0.16], [0.14, 0.07, 0.2], 'dark');
  }
  for (let i = 0; i < 8; i++) {  // the tail: balls in alternating colours make the rings
    const t = i / 7;
    const r = 0.17 - 0.05 * t;
    add([0.42 * t * t + 0.05 * t, 0.22 + bob * 0.5 + 0.35 * Math.sin(Math.PI * t * 0.9), -0.36 - 0.42 * t],
      [r, r, r], i % 2 ? 'dark' : 'light', 'tail');
  }
  add([0, -0.05, 0], [0.95, 0.06, 0.95], 'disc', 'disc');
  return list;
}

// Turns `v` about the vertical axis.
function turn(v, a) {
  const c = Math.cos(a);
  const s = Math.sin(a);
  return [v[0] * c + v[2] * s, v[1], -v[0] * s + v[2] * c];
}

function shade(p, part, n, light) {
  let color = part.color;
  const q = [p[0] - part.c[0], p[1] - part.c[1], p[2] - part.c[2]];
  const ax = Math.abs(q[0]);
  if (part.kind === 'head') {  // the mask, the white brows and cheeks, a dark stripe up the forehead
    if (q[2] > 0.12 && q[1] > -0.04 && q[1] < 0.1 && ax < 0.36) color = 'dark';
    else if (q[2] > 0.1 && q[1] >= 0.1 && q[1] < 0.17 && ax > 0.06 && ax < 0.3) color = 'white';
    else if (q[2] > 0.15 && q[1] < -0.04 && ax > 0.1) color = 'white';
    else if (q[2] > 0.05 && ax < 0.05 && q[1] > 0.12) color = 'dark';
  } else if (part.kind === 'ear') {
    if (q[1] > 0.09) color = 'white';
    else if (q[2] > 0.02) color = 'dark';
  } else if (part.kind === 'disc') {  // stripes and a rim, so the turntable is seen to turn
    const a = Math.atan2(p[2], p[0]);
    color = Math.hypot(p[0], p[2]) > 0.82 || Math.floor((a + Math.PI) / (Math.PI / 6)) % 2 ? 'disc2' : 'disc';
  }
  const d = Math.max(0, n[0] * light[0] + n[1] * light[1] + n[2] * light[2]);
  if ((part.kind === 'eye' || part.kind === 'nose') && d > 0.93) return COLORS.white;  // a glint
  const i = 0.38 + 0.62 * d;
  const level = i < 0.55 ? 0.5 : i < 0.8 ? 0.75 : 1;
  return COLORS[color].map((x) => Math.round(x * level));
}

// Frame `f` as width * height [r, g, b] colours, row after row.
export function renderFrame(f) {
  const N = SIZE;
  const angle = (2 * Math.PI * f) / FRAMES;
  const beat = 2 * Math.PI * 2 * f / FRAMES;  // two hops per turn
  const list = parts(0.05 * Math.abs(Math.sin(beat)), 0.06 * Math.sin(beat));
  const lightRoom = [-0.5, 0.7, 0.6];
  const len = Math.hypot(...lightRoom);
  const light = turn(lightRoom.map((x) => x / len), -angle);
  const cosE = Math.cos(ELEVATION);
  const sinE = Math.sin(ELEVATION);
  const dir = turn([0, -sinE, -cosE], -angle);
  const color = new Array(N * N).fill(null);
  const depth = new Float64Array(N * N).fill(Infinity);
  for (let j = 0; j < N; j++) {
    for (let i = 0; i < N; i++) {
      const sx = ((i + 0.5 - N / 2) * VIEW) / N;
      const sy = ((N / 2 - j - 0.5) * VIEW) / N;
      const o = turn([sx, CENTER_Y + cosE * sy + sinE * 10, -sinE * sy + cosE * 10], -angle);
      let best = Infinity;
      let hit = null;
      for (const part of list) {
        const oc = [0, 1, 2].map((k) => (o[k] - part.c[k]) / part.r[k]);
        const dd = [0, 1, 2].map((k) => dir[k] / part.r[k]);
        const a = dd[0] * dd[0] + dd[1] * dd[1] + dd[2] * dd[2];
        const b = 2 * (oc[0] * dd[0] + oc[1] * dd[1] + oc[2] * dd[2]);
        const c = oc[0] * oc[0] + oc[1] * oc[1] + oc[2] * oc[2] - 1;
        const disc = b * b - 4 * a * c;
        if (disc < 0) continue;
        const t = (-b - Math.sqrt(disc)) / (2 * a);
        if (t > 0 && t < best) {
          best = t;
          hit = part;
        }
      }
      if (!hit) continue;
      const p = [0, 1, 2].map((k) => o[k] + dir[k] * best);
      const n = [0, 1, 2].map((k) => (p[k] - hit.c[k]) / (hit.r[k] * hit.r[k]));
      const nl = Math.hypot(...n);
      color[j * N + i] = shade(p, hit, n.map((x) => x / nl), light);
      depth[j * N + i] = best;
    }
  }
  const out = color.map((c) => c || [0, 0, 0]);
  for (let j = 0; j < N; j++) {
    for (let i = 0; i < N; i++) {
      const k = j * N + i;
      const around = [[i - 1, j], [i + 1, j], [i, j - 1], [i, j + 1]]
        .filter(([x, y]) => x >= 0 && y >= 0 && x < N && y < N).map(([x, y]) => y * N + x);
      if (!color[k]) {
        if (around.some((m) => color[m])) out[k] = OUTLINE;
      } else if (around.some((m) => color[m] && depth[m] < depth[k] - 0.18)) {
        out[k] = color[k].map((x) => Math.round(x * 0.55));  // a nearer part in front: outline
      }
    }
  }
  return out;
}

export function makeRaccoon() {
  const frames = Array.from({ length: FRAMES }, (_, f) => renderFrame(f).map(([r, g, b]) => rgb565(r, g, b)));
  return encodeAnimation({ width: SIZE, height: SIZE, frameMs: FRAME_MS, frames });
}

if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  const root = join(dirname(fileURLToPath(import.meta.url)), '..');
  const file = join(root, 'assets', 'boot', 'raccoon.anim');
  const bytes = makeRaccoon();
  const anim = decodeAnimation(bytes);
  await mkdir(dirname(file), { recursive: true });
  await writeFile(file, bytes);
  console.log(`${file}: ${bytes.length} bytes, ${anim.frameCount} frames of ${anim.width}x${anim.height}, ${anim.palette.length} colours`);
}
