// Makes the built-in startup animations: a pixel-art raccoon, cat and monkey that spin on a
// turntable and bob along. Each animal is a handful of ellipsoids, ray-cast from a camera
// slightly above it with the light fixed in the room, so its front, side and tail come round
// as it turns. Shading is posterized to three tones and the edges get a dark outline, which
// gives the pixel-art look when the firmware shows it three times enlarged.
//
//   node tools/make_boot_animals.mjs    writes assets/boot/<animal>.anim
//
// The firmware embeds those files (tools/embed_assets.py); run this again only to change an
// animal, and commit the result.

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
const OUTLINE = [34, 34, 46];

// Every animal: its colours (each needs "white" for the glint in the eyes, and "disc" and
// "disc2" for the turntable), its parts and the patterns painted on them. Parts are
// ellipsoids: centre, radii, colour, kind. y is up, z points at the camera at frame 0.
// `bob` lifts the body on the beat, `arm` swings between -0.06 and 0.06.
const ANIMALS = {
  raccoon: {
    colors: {
      fur: [146, 148, 158], light: [198, 200, 208], white: [236, 236, 240], dark: [50, 50, 60],
      black: [16, 16, 20], disc: [64, 52, 92], disc2: [112, 92, 158],
    },
    parts(add, bob, arm) {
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
    },
    paint(kind, q, color) {
      const ax = Math.abs(q[0]);
      if (kind === 'head') {  // the mask, the white brows and cheeks, a dark stripe up the forehead
        if (q[2] > 0.12 && q[1] > -0.04 && q[1] < 0.1 && ax < 0.36) return 'dark';
        if (q[2] > 0.1 && q[1] >= 0.1 && q[1] < 0.17 && ax > 0.06 && ax < 0.3) return 'white';
        if (q[2] > 0.15 && q[1] < -0.04 && ax > 0.1) return 'white';
        if (q[2] > 0.05 && ax < 0.05 && q[1] > 0.12) return 'dark';
      } else if (kind === 'ear') {
        if (q[1] > 0.09) return 'white';
        if (q[2] > 0.02) return 'dark';
      }
      return color;
    },
  },

  // A ginger tabby, sitting, with its tail up behind it.
  cat: {
    colors: {
      fur: [234, 144, 60], stripe: [176, 92, 34], white: [242, 238, 230], pink: [238, 146, 156],
      eye: [150, 214, 84], black: [16, 16, 20], disc: [36, 78, 92], disc2: [66, 140, 158],
    },
    parts(add, bob, arm) {
      add([0, 0.52 + bob, -0.02], [0.36, 0.5, 0.32], 'fur', 'body');
      add([0, 0.6 + bob, 0.14], [0.22, 0.32, 0.22], 'white');
      add([0, 1.18 + bob, 0.04], [0.38, 0.31, 0.33], 'fur', 'head');
      add([0, 1.07 + bob, 0.3], [0.15, 0.09, 0.1], 'white');
      add([0, 1.13 + bob, 0.395], [0.045, 0.03, 0.03], 'pink', 'nose');
      for (const s of [-1, 1]) {
        add([s * 0.14, 1.22 + bob, 0.29], [0.07, 0.075, 0.05], 'eye', 'eye');
        add([s * 0.23, 1.46 + bob, 0.0], [0.1, 0.17, 0.05], 'fur', 'ear');
        add([s * 0.27, 0.2 + bob * 0.5, 0.0], [0.17, 0.2, 0.26], 'fur', 'body');      // haunch
        add([s * 0.25, 0.04, 0.2], [0.08, 0.04, 0.12], 'white');                      // hind paw
        add([s * 0.14, 0.36 + bob, 0.23], [0.09, 0.27, 0.09], 'fur', 'leg');          // front leg
        add([s * 0.14, 0.06 + Math.max(0, s * arm) * 1.5, 0.27], [0.09, 0.06, 0.11], 'white');  // paw taps
      }
      for (let i = 0; i < 26; i++) {  // the tail, up behind it like a question mark, swaying
        const t = i / 25;
        const r = 0.08 - 0.012 * t;
        add([0.12 * t + 0.14 * t * t + arm * 2 * t * t, 0.12 + 1.0 * t * t, -0.3 - 0.3 * t + 0.12 * t * t],
          [r, r, r], Math.floor(t * 7) % 2 || t > 0.9 ? 'stripe' : 'fur', 'tail');
      }
    },
    paint(kind, q, color) {
      const ax = Math.abs(q[0]);
      if (kind === 'head') {  // stripes up the forehead
        if (q[1] > 0.13 && q[2] > 0.05 && ax < 0.17 && Math.abs(Math.sin(q[0] * 42)) > 0.72) return 'stripe';
        if (q[1] > -0.02 && q[1] < 0.06 && ax > 0.27 && q[2] > 0) return 'stripe';  // cheek lines
      } else if (kind === 'ear') {
        if (q[2] > 0.02 && ax < 0.05 && q[1] < 0.1) return 'pink';
      } else if (kind === 'eye') {
        if (ax < 0.018 && q[2] > 0) return 'black';  // the slit pupil
      } else if (kind === 'body' || kind === 'leg') {  // tabby bands round the body
        if (Math.sin(q[1] * 24 + (kind === 'leg' ? 1 : 0)) > 0.55 && q[2] < 0.22) return 'stripe';
      }
      return color;
    },
  },

  // A brown monkey with a beige face, waving a banana.
  monkey: {
    colors: {
      fur: [128, 84, 52], skin: [228, 188, 146], light: [244, 214, 178], dark: [70, 40, 24],
      black: [16, 16, 20], white: [240, 236, 230], yellow: [250, 216, 64], disc: [40, 86, 50],
      disc2: [78, 150, 92],
    },
    parts(add, bob, arm) {
      add([0, 0.55 + bob, -0.02], [0.37, 0.5, 0.32], 'fur', 'body');
      add([0, 0.52 + bob, 0.13], [0.25, 0.34, 0.22], 'skin');
      add([0, 1.2 + bob, 0.02], [0.36, 0.34, 0.33], 'fur', 'head');
      add([0, 1.18 + bob, 0.18], [0.27, 0.25, 0.18], 'skin', 'face');
      add([0, 1.06 + bob, 0.32], [0.16, 0.1, 0.1], 'light', 'muzzle');
      for (const s of [-1, 1]) {
        add([s * 0.1, 1.25 + bob, 0.33], [0.05, 0.06, 0.04], 'black', 'eye');
        add([s * 0.38, 1.22 + bob, 0.0], [0.05, 0.12, 0.12], 'skin', 'ear');
        add([s * 0.22, 0.24 + bob * 0.5, 0.04], [0.15, 0.18, 0.22], 'fur');            // haunch
        add([s * 0.2, 0.05, 0.18], [0.13, 0.05, 0.17], 'skin');                         // foot
      }
      add([-0.36, 0.6 + bob - arm, 0.08], [0.09, 0.3, 0.09], 'fur');                     // arm down
      add([-0.34, 0.3 + bob - arm, 0.16], [0.08, 0.07, 0.08], 'skin');                   // its hand
      const wave = bob + arm * 1.5;
      add([0.42, 1.02 + wave, 0.06], [0.09, 0.3, 0.09], 'fur');                          // arm up
      add([0.43, 1.33 + wave, 0.08], [0.08, 0.07, 0.08], 'skin');                        // its hand
      for (let k = 0; k < 7; k++) {  // a curved banana, the stem at the top
        const t = k / 6;
        const r = k === 6 ? 0.03 : 0.05 - 0.012 * Math.abs(2 * t - 1);
        add([0.44 + 0.09 * Math.sin(Math.PI * t), 1.36 + 0.3 * t + wave, 0.1], [r, 0.05, r], k === 6 ? 'dark' : 'yellow');
      }
      for (let i = 0; i < 40; i++) {  // a long tail that curls at the end
        const t = i / 39;
        const a = Math.PI * 1.6 * t * t;
        add([0.1 * Math.sin(2 * Math.PI * t) + arm * t, 0.12 + 0.55 * t + 0.3 * Math.sin(a) * t,
          -0.3 - 0.45 * Math.sin(Math.PI * 0.55 * t) - 0.25 * (1 - Math.cos(a)) * t], [0.055, 0.055, 0.055], 'fur', 'tail');
      }
    },
    paint(kind, q, color) {
      const ax = Math.abs(q[0]);
      if (kind === 'face') {  // a heart-shaped face: the fur dips in at the top
        if (q[1] > 0.13 && ax < 0.05) return 'fur';
      } else if (kind === 'muzzle') {
        if (q[2] > 0.05 && ax < 0.08 && q[1] > -0.045 && q[1] < -0.02) return 'dark';  // the mouth
        if (q[2] > 0.07 && ax > 0.015 && ax < 0.045 && q[1] > 0.04) return 'dark';     // nostrils
      } else if (kind === 'ear') {
        if (Math.hypot(q[1] / 0.12, q[2] / 0.12) > 0.72) return 'fur';
      }
      return color;
    },
  },
};

export const ANIMAL_NAMES = Object.keys(ANIMALS);

// Turns `v` about the vertical axis.
function turn(v, a) {
  const c = Math.cos(a);
  const s = Math.sin(a);
  return [v[0] * c + v[2] * s, v[1], -v[0] * s + v[2] * c];
}

function shade(animal, p, part, n, light) {
  let color = part.color;
  if (part.kind === 'disc') {  // stripes and a rim, so the turntable is seen to turn
    const a = Math.atan2(p[2], p[0]);
    color = Math.hypot(p[0], p[2]) > 0.82 || Math.floor((a + Math.PI) / (Math.PI / 6)) % 2 ? 'disc2' : 'disc';
  } else {
    color = animal.paint(part.kind, [p[0] - part.c[0], p[1] - part.c[1], p[2] - part.c[2]], color);
  }
  const d = Math.max(0, n[0] * light[0] + n[1] * light[1] + n[2] * light[2]);
  if ((part.kind === 'eye' || part.kind === 'nose') && d > 0.93) return animal.colors.white;  // a glint
  const i = 0.38 + 0.62 * d;
  const level = i < 0.55 ? 0.5 : i < 0.8 ? 0.75 : 1;
  return animal.colors[color].map((x) => Math.round(x * level));
}

// Frame `f` of `name` as width * height [r, g, b] colours, row after row.
export function renderFrame(name, f) {
  const animal = ANIMALS[name];
  const N = SIZE;
  const angle = (2 * Math.PI * f) / FRAMES;
  const beat = 2 * Math.PI * 2 * f / FRAMES;  // two hops per turn
  const list = [];
  const add = (c, r, color, kind = color) => list.push({ c, r, color, kind });
  animal.parts(add, 0.05 * Math.abs(Math.sin(beat)), 0.06 * Math.sin(beat));
  add([0, -0.05, 0], [0.95, 0.06, 0.95], 'disc', 'disc');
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
      color[j * N + i] = shade(animal, p, hit, n.map((x) => x / nl), light);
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

export function makeAnimation(name) {
  if (!ANIMALS[name]) throw new Error(`no animal "${name}"`);
  const frames = Array.from({ length: FRAMES }, (_, f) => renderFrame(name, f).map(([r, g, b]) => rgb565(r, g, b)));
  return encodeAnimation({ width: SIZE, height: SIZE, frameMs: FRAME_MS, frames });
}

if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  const root = join(dirname(fileURLToPath(import.meta.url)), '..');
  for (const name of ANIMAL_NAMES) {
    const file = join(root, 'assets', 'boot', `${name}.anim`);
    const bytes = makeAnimation(name);
    const anim = decodeAnimation(bytes);
    await mkdir(dirname(file), { recursive: true });
    await writeFile(file, bytes);
    console.log(`${file}: ${bytes.length} bytes, ${anim.frameCount} frames of ${anim.width}x${anim.height}, ${anim.palette.length} colours`);
  }
}
