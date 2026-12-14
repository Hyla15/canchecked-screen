// Makes the animals that walk over a page's background: the same pixel-art raccoon, cat and
// monkey as the startup screen (tools/make_boot_animals.mjs), now as small figures seen from
// the side, in every pose their scenes need (web/js/model/critters.js), plus their props (a
// rubbish bin, a fish bone, a butterfly, a banana peel ...). Each animal is a handful of
// ellipsoids, ray-cast with the light fixed on the screen, shaded in three tones and outlined,
// at 48 x 48 pixels; the firmware shows them twice enlarged.
//
//   node tools/make_critters.mjs           writes assets/critters/<animal>.anim
//   node tools/make_critters.mjs --sheet=DIR  also writes DIR/<animal>.png, every frame enlarged
//
// The frames are in the order of web/js/model/critter_frames.js; colour 0 is see-through. The
// firmware embeds the files (tools/embed_assets.py); run this again only to change an animal,
// and commit the result.

import { mkdir, writeFile } from 'node:fs/promises';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

import { decodeAnimation, encodeAnimation, rgb565 } from '../web/js/model/boot_anim.js';
import {
  ANCHOR_FEET, ANCHOR_HAND, ANCHOR_MID, FRAMES, SPRITE,
} from '../web/js/model/critter_frames.js';
import { encodePng } from './png.mjs';

const PPU = 20;              // pixels per world unit
const OUTLINE = [30, 30, 40];
const DEG = Math.PI / 180;

// ---- the renderer -------------------------------------------------------------------------

const rotX = (a) => [[1, 0, 0], [0, Math.cos(a), -Math.sin(a)], [0, Math.sin(a), Math.cos(a)]];
const rotY = (a) => [[Math.cos(a), 0, Math.sin(a)], [0, 1, 0], [-Math.sin(a), 0, Math.cos(a)]];
const rotZ = (a) => [[Math.cos(a), -Math.sin(a), 0], [Math.sin(a), Math.cos(a), 0], [0, 0, 1]];
const mul = (a, b) => a.map((row) => [0, 1, 2].map((j) => row[0] * b[0][j] + row[1] * b[1][j] + row[2] * b[2][j]));
const apply = (m, v) => m.map((row) => row[0] * v[0] + row[1] * v[1] + row[2] * v[2]);
const transpose = (m) => [0, 1, 2].map((i) => [0, 1, 2].map((j) => m[j][i]));
const norm = (v) => {
  const l = Math.hypot(...v) || 1;
  return v.map((x) => x / l);
};

// Ray-casts ellipsoid `parts` ({ c, r, color, kind }) into a SPRITE x SPRITE frame of [r, g, b]
// or null. The camera: `pivot` (world) lands on pixel `at`; the animal is turned `yaw` degrees
// (negative: its front towards the viewer), `spin` degrees in the picture plane (around the
// pivot; positive is counter-clockwise) and `roll` degrees about its own long axis; the camera
// looks `elev` degrees down on it.
function render(parts, colors, paint, {
  pivot = [0, 0, 0], at = ANCHOR_FEET, yaw = -22, elev = 10, spin = 0, roll = 0,
} = {}) {
  const N = SPRITE;
  const m = mul(mul(mul(rotX(elev * DEG), rotY(yaw * DEG)), rotZ(spin * DEG)), rotX(roll * DEG));
  const mt = transpose(m);
  const dir = apply(mt, [0, 0, -1]);
  const light = apply(mt, norm([-0.45, 0.75, 0.6]));
  const color = new Array(N * N).fill(null);
  const depth = new Float64Array(N * N).fill(Infinity);
  for (let j = 0; j < N; j++) {
    for (let i = 0; i < N; i++) {
      const cam = [(i + 0.5 - at[0]) / PPU, (at[1] - j - 0.5) / PPU, 20];
      const w = apply(mt, cam);
      const o = [w[0] + pivot[0], w[1] + pivot[1], w[2] + pivot[2]];
      let best = Infinity;
      let hit = null;
      for (const part of parts) {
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
      const n = norm([0, 1, 2].map((k) => (p[k] - hit.c[k]) / (hit.r[k] * hit.r[k])));
      const name = paint(hit.kind, [p[0] - hit.c[0], p[1] - hit.c[1], p[2] - hit.c[2]], hit.color);
      const d = Math.max(0, n[0] * light[0] + n[1] * light[1] + n[2] * light[2]);
      const shine = hit.kind === 'eye' || hit.kind === 'nose' || hit.kind === 'eyeWide';
      if (shine && d > 0.9) {
        color[j * N + i] = [250, 250, 250];
      } else {
        const lit = 0.38 + 0.62 * d;
        const level = lit < 0.55 ? 0.55 : lit < 0.8 ? 0.78 : 1;
        color[j * N + i] = colors[name].map((x) => Math.round(x * level));
      }
      depth[j * N + i] = best;
    }
  }
  return outline(color, depth);
}

// A dark outline round the figure, and where a nearer part lies over a farther one.
function outline(color, depth) {
  const N = SPRITE;
  const out = color.slice();
  for (let j = 0; j < N; j++) {
    for (let i = 0; i < N; i++) {
      const k = j * N + i;
      const around = [[i - 1, j], [i + 1, j], [i, j - 1], [i, j + 1]]
        .filter(([x, y]) => x >= 0 && y >= 0 && x < N && y < N).map(([x, y]) => y * N + x);
      if (!color[k]) {
        if (around.some((m) => color[m])) out[k] = OUTLINE;
      } else if (around.some((m) => color[m] && depth[m] < depth[k] - 0.22)) {
        out[k] = color[k].map((x) => Math.round(x * 0.5));
      }
    }
  }
  return out;
}

// ---- building blocks -------------------------------------------------------------------------

function builder() {
  const parts = [];
  const add = (c, r, color, kind = color) => {
    parts.push({ c, r: Array.isArray(r) ? r : [r, r, r], color, kind });
  };
  // Balls from a to b, radius ra to rb.
  const limb = (a, b, ra, rb, color, kind = color, n = 5) => {
    for (let i = 0; i < n; i++) {
      const t = n === 1 ? 0 : i / (n - 1);
      const r = ra + (rb - ra) * t;
      add([0, 1, 2].map((k) => a[k] + (b[k] - a[k]) * t), [r, r, r], color, kind);
    }
  };
  // Balls along points [x, y, z, r].
  const chain = (points, color, kindOf = () => color, colorOf = () => color) => {
    points.forEach((p, i) => add([p[0], p[1], p[2]], [p[3], p[3], p[3]], colorOf(i, points.length), kindOf(i, points.length)));
  };
  return { parts, add, limb, chain };
}

// Diagonal walk: per leg [x offset, lift] at phase `phase` (radians).
function gait(phase, legPhase, stride, lift) {
  const p = phase + legPhase;
  return [stride * Math.sin(p), lift * Math.max(0, Math.cos(p))];
}

// ---- the raccoon -------------------------------------------------------------------------

const RACCOON_COLORS = {
  fur: [146, 148, 158], light: [198, 200, 208], white: [236, 236, 240], dark: [52, 52, 62], black: [16, 16, 20],
  pink: [214, 140, 150],
};

function raccoonPaint(kind, q, color) {
  if (kind === 'head') {  // the mask over the eyes, white brows and cheeks
    if (q[1] > -0.035 && q[1] < 0.075 && q[0] > -0.04) return 'dark';
    if (q[1] >= 0.075 && q[1] < 0.12 && q[0] > 0.02) return 'white';
    if (q[1] <= -0.035 && q[0] > 0.06) return 'white';
  } else if (kind === 'ear') {
    if (q[1] > 0.035) return 'white';
    return 'dark';
  } else if (kind === 'faceFront') {  // head seen from the front: the mask is a band across
    if (q[1] > -0.03 && q[1] < 0.075 && q[2] > 0.0) return 'dark';
    if (q[1] >= 0.075 && q[1] < 0.12 && q[2] > 0.06) return 'white';
    if (q[1] <= -0.03 && q[2] > 0.1) return 'white';
  }
  return color;
}

// The raccoon on four legs. o: { phase, stride, lift, crouch, bob, headDy, headDx, tailUp,
// eyes: 'open'|'closed'|'wide', legSpread, runPairs }.
function raccoonQuad(o = {}) {
  const { parts, add, limb, chain } = builder();
  const crouch = o.crouch || 0;
  const by = 0.5 - 0.14 * crouch + (o.bob || 0);
  add([0.02, by, 0], [0.44, 0.27 - 0.03 * crouch, 0.26], 'fur', 'body');
  add([0.0, by - 0.09, 0], [0.34, 0.17, 0.22], 'light');
  add([-0.27, by + 0.01, 0], [0.29, 0.29 - 0.03 * crouch, 0.27], 'fur', 'body');
  const hx = 0.5 + (o.headDx || 0);
  const hy = by + 0.13 + (o.headDy || 0) - 0.06 * crouch;
  add([hx, hy, 0], [0.24, 0.21, 0.23], 'fur', 'head');
  add([hx + 0.21, hy - 0.06, 0], [0.12, 0.085, 0.1], 'light');
  add([hx + 0.32, hy - 0.04, 0], [0.045, 0.04, 0.045], 'black', 'nose');
  for (const s of [-1, 1]) {
    eye(add, [hx + 0.11, hy + 0.04, s * 0.15], o.eyes, 'black');
    add([hx - 0.08, hy + 0.2, s * 0.12], [0.075, 0.085, 0.04], 'fur', 'ear');
  }
  // Legs: front and back pairs; the far ones a bit darker.
  const legs = [[0.25, 0, 1], [0.25, Math.PI, -1], [-0.3, Math.PI, 1], [-0.3, 0, -1]];
  legs.forEach(([x, lp, s], i) => {
    const pair = o.runPairs ? (x > 0 ? 0 : Math.PI) : lp;
    const [dx, up] = gait(o.phase || 0, pair, o.stride || 0, o.lift || 0);
    const spread = (o.legSpread || 0) * (x > 0 ? 1 : -1);
    const hip = [x, by - 0.12, s * 0.13];
    const foot = [x + dx + spread, 0.05 + up, s * 0.14];
    limb(hip, foot, 0.075, 0.065, s > 0 ? 'dark' : 'black', 'leg', 4);
    add([foot[0] + 0.03, foot[1] - 0.01, foot[2]], [0.08, 0.045, 0.06], 'dark', 'paw');
    if (i < 0) add(hip, 0.1, 'fur');
  });
  // The ringed tail.
  const up = o.tailUp ?? 0.18;
  const pts = [];
  for (let i = 0; i < 8; i++) {
    const t = i / 7;
    pts.push([-0.5 - 0.48 * t, by + 0.06 + up * Math.sin(Math.PI * t * 0.9) - 0.05 * t, -0.02, 0.13 - 0.04 * t]);
  }
  chain(pts, 'light', () => 'tail', (i) => (i % 2 ? 'dark' : 'light'));
  return parts;
}

function eye(add, c, state, color) {
  if (state === 'closed') {
    add(c, [0.045, 0.012, 0.03], 'black', 'eyeClosed');
  } else if (state === 'wide') {
    add(c, [0.06, 0.07, 0.04], 'white', 'eyeWide');
    add([c[0] + 0.02, c[1], c[2] + Math.sign(c[2] || 1) * 0.025], [0.022, 0.026, 0.022], 'black', 'eye');
  } else {
    add(c, [0.04, 0.05, 0.035], color, 'eye');
  }
}

// Sitting upright, seen from the side (yaw turns it towards the viewer).
function raccoonSit(o = {}) {
  const { parts, add, limb, chain } = builder();
  add([-0.12, 0.3, 0], [0.32, 0.29, 0.28], 'fur', 'body');
  add([0.04, 0.6, 0], [0.27, 0.36, 0.26], 'fur', 'body');
  add([0.12, 0.55, 0], [0.18, 0.27, 0.2], 'light');
  const hx = 0.14 + (o.headDx || 0);
  const hy = 1.02 + (o.headDy || 0);
  add([hx, hy, 0], [0.25, 0.22, 0.24], 'fur', o.front ? 'faceFront' : 'head');
  add([hx + 0.2, hy - 0.06, 0], [0.12, 0.085, 0.1], 'light');
  add([hx + 0.31, hy - 0.04, 0], [0.045, 0.04, 0.045], 'black', 'nose');
  for (const s of [-1, 1]) {
    eye(add, [hx + 0.12, hy + 0.04, s * 0.15], o.eyes, 'black');
    add([hx - 0.08, hy + (o.earsUp ? 0.25 : 0.2), s * 0.13], [0.075, o.earsUp ? 0.1 : 0.085, 0.04], 'fur', 'ear');
    if (o.armsUp) {
      limb([0.1, 0.78, s * 0.22], [0.2, 1.2, s * 0.34], 0.07, 0.065, 'dark', 'leg', 5);
      add([0.21, 1.27, s * 0.35], [0.07, 0.06, 0.06], 'dark', 'paw');
    } else {
      limb([0.16, 0.62, s * 0.15], [0.22, 0.06, s * 0.14], 0.07, 0.065, s > 0 ? 'dark' : 'black', 'leg', 5);
      add([0.26, 0.04, s * 0.14], [0.08, 0.045, 0.06], 'dark', 'paw');
    }
    add([0.0, 0.05, s * 0.2], [0.16, 0.05, 0.08], 'dark', 'paw');
  }
  if (o.mouth) add([hx + 0.22, hy - 0.13, 0], [0.04, 0.035, 0.04], 'black', 'mouth');
  const pts = [];
  for (let i = 0; i < 8; i++) {
    const t = i / 7;
    pts.push([-0.42 - 0.45 * t, 0.12 + 0.12 * Math.sin(Math.PI * t), -0.05, 0.12 - 0.035 * t]);
  }
  chain(pts, 'light', () => 'tail', (i) => (i % 2 ? 'dark' : 'light'));
  return parts;
}

// Curled up asleep, the tail round the front.
function raccoonSleep(breath) {
  const { parts, add, chain } = builder();
  add([0, 0.29, 0], [0.42, 0.28 + breath, 0.32], 'fur', 'body');
  add([-0.25, 0.27, 0], [0.24, 0.24 + breath, 0.28], 'fur', 'body');
  const hx = 0.32;
  const hy = 0.2;
  add([hx, hy, 0.06], [0.22, 0.18, 0.21], 'fur', 'head');
  add([hx + 0.18, hy - 0.06, 0.08], [0.1, 0.07, 0.09], 'light');
  add([hx + 0.27, hy - 0.05, 0.08], [0.04, 0.035, 0.04], 'black', 'nose');
  eye(add, [hx + 0.1, hy + 0.03, 0.2], 'closed');
  add([hx - 0.08, hy + 0.17, 0.1], [0.07, 0.07, 0.04], 'fur', 'ear');
  const pts = [];
  for (let i = 0; i < 9; i++) {
    const t = i / 8;
    const a = Math.PI * (1.05 + 0.85 * t);
    pts.push([0.05 + 0.48 * Math.cos(a) * -1, 0.1 + 0.05 * Math.sin(Math.PI * t), 0.22 + 0.12 * Math.sin(a) * -1, 0.12 - 0.03 * t]);
  }
  chain(pts, 'light', () => 'tail', (i) => (i % 2 ? 'dark' : 'light'));
  return parts;
}

// Head and paws over the rim of the bin (the bin is drawn over the rest).
function raccoonPeek(front) {
  const { parts, add } = builder();
  add([0, 0.1, 0], [0.26, 0.3, 0.24], 'fur', 'body');
  const hy = 0.5;
  add([0, hy, 0], [0.25, 0.22, 0.24], 'fur', front ? 'faceFront' : 'head');
  add([0.2, hy - 0.06, 0], [0.12, 0.085, 0.1], 'light');
  add([0.31, hy - 0.04, 0], [0.045, 0.04, 0.045], 'black', 'nose');
  for (const s of [-1, 1]) {
    eye(add, [0.12, hy + 0.04, s * 0.15], 'open', 'black');
    add([-0.08, hy + 0.2, s * 0.13], [0.075, 0.085, 0.04], 'fur', 'ear');
    add([0.1, 0.27, s * 0.24], [0.08, 0.06, 0.07], 'dark', 'paw');
  }
  return parts;
}

function raccoonFrames() {
  const r = (parts, opts) => render(parts, RACCOON_COLORS, raccoonPaint, opts);
  const out = {};
  for (let f = 0; f < 6; f++) {
    const phase = (2 * Math.PI * f) / 6;
    out[`walk${f}`] = r(raccoonQuad({ phase, stride: 0.13, lift: 0.07, bob: 0.015 * Math.cos(2 * phase) }));
    out[`sneak${f}`] = r(raccoonQuad({ phase, stride: 0.1, lift: 0.05, crouch: 1, headDy: -0.06, headDx: 0.06, tailUp: 0.05 }));
  }
  for (let f = 0; f < 4; f++) {
    const phase = (2 * Math.PI * f) / 4;
    out[`run${f}`] = r(raccoonQuad({ phase, stride: 0.22, lift: 0.1, runPairs: true, bob: 0.04 * Math.sin(phase), tailUp: 0.02, headDy: -0.03 }));
  }
  out.sit = r(raccoonSit({}));
  out.look0 = r(raccoonSit({ front: true }), { yaw: -78 });
  out.look1 = r(raccoonSit({ front: true, eyes: 'closed' }), { yaw: -78 });
  out.sleep0 = r(raccoonSleep(0));
  out.sleep1 = r(raccoonSleep(0.025));
  out.startle = r(raccoonSit({ front: true, eyes: 'wide', armsUp: true, earsUp: true, mouth: true }), { yaw: -80 });
  out.hold0 = r(raccoonQuad({ crouch: 1.4, legSpread: 0.14, eyes: 'closed', headDy: -0.08, tailUp: 0 }));
  out.hold1 = r(raccoonQuad({ crouch: 1.5, legSpread: 0.16, eyes: 'closed', headDy: -0.1, tailUp: 0.03 }));
  // Diving into the bin: nose first, pitched down round its middle.
  out.dive0 = r(raccoonQuad({ phase: 1.2, stride: 0.16, lift: 0.08, tailUp: 0.3 }), { pivot: [0, 0.5, 0], at: [24, 28], spin: -35 });
  out.dive1 = r(raccoonQuad({ phase: 0.3, stride: 0.05, lift: 0.02, tailUp: 0.4, headDy: -0.05 }), { pivot: [0, 0.5, 0], at: [24, 24], spin: -80 });
  out.peek0 = r(raccoonPeek(true), { yaw: -80 });
  out.peek1 = r(raccoonPeek(false), { yaw: -18 });
  return out;
}

// ---- the cat ---------------------------------------------------------------------------------

const CAT_COLORS = {
  fur: [234, 144, 60], stripe: [176, 92, 34], white: [242, 238, 230], pink: [238, 146, 156],
  eye: [150, 214, 84], black: [16, 16, 20],
};

function catPaint(kind, q, color) {
  if (kind === 'body') {
    if (Math.sin(q[0] * 26) > 0.55 && q[1] > -0.05) return 'stripe';
  } else if (kind === 'head') {
    if (q[1] > 0.1 && Math.abs(q[2]) < 0.09 && Math.sin(q[2] * 60) > 0.2) return 'stripe';
  } else if (kind === 'headFront') {
    if (q[1] > 0.1 && q[2] > 0 && Math.abs(q[0]) < 0.1 && Math.sin(q[0] * 60) > 0.2) return 'stripe';
  } else if (kind === 'ear') {
    if (q[2] * 0 + q[1] < 0.03 && Math.abs(q[0]) < 0.03) return 'pink';
  } else if (kind === 'eye') {
    if (Math.abs(q[0]) < 0.012 || Math.abs(q[2]) < 0.006) return 'black';
  }
  return color;
}

function catEye(add, c, state) {
  if (state === 'closed') add(c, [0.045, 0.012, 0.03], 'black', 'eyeClosed');
  else if (state === 'wide') {
    add(c, [0.065, 0.075, 0.045], 'eye', 'eyeWide');
    add([c[0] + 0.03, c[1], c[2] + Math.sign(c[2] || 1) * 0.03], [0.03, 0.04, 0.025], 'black', 'eye');
  } else add(c, [0.045, 0.05, 0.035], 'eye', 'eye');
}

// The cat on four legs. o: { phase, stride, lift, crouch, rump, stretch, tail: [up, curl],
// eyes, arch, runPairs, frontReach, backReach, legSpread, earsFlat }.
function catQuad(o = {}) {
  const { parts, add, limb, chain } = builder();
  const crouch = o.crouch || 0;
  const arch = o.arch || 0;
  const by = 0.56 - 0.24 * crouch + 0.22 * arch + (o.bob || 0);
  const len = 1 + (o.stretch || 0);
  add([0.02, by + 0.05 * arch, 0], [0.4 * len, 0.18 + 0.05 * arch, 0.18], 'fur', 'body');
  add([-0.27 * len, by + (o.rump || 0), 0], [0.2, 0.2, 0.19], 'fur', 'body');
  add([0.27 * len, by - 0.02, 0], [0.19, 0.2, 0.19], 'fur', 'body');
  add([0.33 * len, by - 0.08, 0], [0.12, 0.14, 0.15], 'white');
  const hx = 0.52 * len + (o.headDx || 0);
  const hy = by + 0.22 - 0.1 * crouch + (o.headDy || 0) - 0.18 * arch;
  add([hx, hy, 0], [0.21, 0.18, 0.2], 'fur', 'head');
  add([hx + 0.15, hy - 0.06, 0], [0.09, 0.07, 0.09], 'white');
  add([hx + 0.235, hy - 0.035, 0], [0.03, 0.025, 0.03], 'pink', 'nose');
  for (const s of [-1, 1]) {
    catEye(add, [hx + 0.11, hy + 0.04, s * 0.12], o.eyes);
    if (o.earsFlat) add([hx - 0.1, hy + 0.12, s * 0.15], [0.09, 0.05, 0.05], 'fur', 'ear');
    else add([hx - 0.04, hy + 0.2, s * 0.11], [0.06, 0.1, 0.04], 'fur', 'ear');
  }
  const legs = [[0.27 * len, 0, 1], [0.27 * len, Math.PI, -1], [-0.28 * len, Math.PI, 1], [-0.28 * len, 0, -1]];
  for (const [x, lp, s] of legs) {
    const front = x > 0;
    const pair = o.runPairs ? (front ? 0 : Math.PI) : lp;
    const [dx, up] = gait(o.phase || 0, pair, o.stride || 0, o.lift || 0);
    const reach = front ? (o.frontReach || 0) : -(o.backReach || 0);
    const spread = (o.legSpread || 0) * (front ? 1 : -1);
    const hip = [x, by - 0.1, s * 0.1];
    const foot = [x + dx + reach + spread, 0.04 + up + Math.abs(reach) * 0.35, s * 0.11];
    limb(hip, foot, 0.06, 0.05, 'fur', 'leg', 5);
    add([foot[0] + 0.03, foot[1] - 0.005, foot[2]], [0.07, 0.04, 0.05], 'white', 'paw');
  }
  const [tu, curl] = o.tail || [0.7, 0.18];
  const pts = [];
  for (let i = 0; i < 12; i++) {
    const t = i / 11;
    pts.push([-0.45 * len - 0.18 * t + curl * t * t, by + 0.05 + tu * t - (tu < 0.2 ? 0.0 : 0) + (o.bristle ? 0 : 0), -0.02,
      (o.bristle ? 0.085 : 0.06) - 0.012 * t]);
  }
  chain(pts, 'fur', () => 'tail', (i) => (i % 3 === 2 || i === 11 ? 'stripe' : 'fur'));
  return parts;
}

function catSit(o = {}) {
  const { parts, add, limb, chain } = builder();
  add([-0.1, 0.24, 0], [0.27, 0.24, 0.24], 'fur', 'body');
  add([0.07, 0.55, 0], [0.19, 0.32, 0.19], 'fur', 'body');
  add([0.17, 0.55, 0], [0.11, 0.22, 0.14], 'white');
  const hx = 0.16 + (o.headDx || 0);
  const hy = 0.98 + (o.headDy || 0);
  add([hx, hy, 0], [0.21, 0.18, 0.2], 'fur', o.front ? 'headFront' : 'head');
  add([hx + 0.15, hy - 0.06, 0], [0.09, 0.07, 0.09], 'white');
  add([hx + 0.235, hy - 0.035, 0], [0.03, 0.025, 0.03], 'pink', 'nose');
  for (const s of [-1, 1]) {
    catEye(add, [hx + 0.11, hy + 0.04, s * 0.12], o.eyes);
    add([hx - 0.04, hy + 0.2, s * 0.11], [0.06, 0.1, 0.04], 'fur', 'ear');
    const washing = o.wash && s > 0;
    if (washing) {
      limb([0.15, 0.62, s * 0.12], [hx + 0.12, hy - 0.12 + o.wash, s * 0.16], 0.06, 0.05, 'fur', 'leg', 5);
      add([hx + 0.14, hy - 0.1 + o.wash, s * 0.17], [0.06, 0.05, 0.05], 'white', 'paw');
    } else {
      limb([0.15, 0.55, s * 0.11], [0.2, 0.05, s * 0.1], 0.06, 0.05, 'fur', 'leg', 5);
      add([0.23, 0.035, s * 0.1], [0.07, 0.04, 0.05], 'white', 'paw');
    }
    add([-0.02, 0.04, s * 0.17], [0.12, 0.04, 0.06], 'white', 'paw');
  }
  if (o.tongue) add([hx + 0.2, hy - 0.12, 0.03], [0.03, 0.025, 0.03], 'pink');
  const pts = [];
  for (let i = 0; i < 12; i++) {
    const t = i / 11;
    pts.push([-0.3 - 0.1 * Math.sin(Math.PI * t) + 0.5 * t * t, 0.06, 0.1 + 0.25 * t, 0.055]);
  }
  chain(pts, 'fur', () => 'tail', (i) => (i % 3 === 2 ? 'stripe' : 'fur'));
  return parts;
}

function catSleep(breath) {
  const { parts, add, chain } = builder();
  add([0, 0.25, 0], [0.4, 0.24 + breath, 0.3], 'fur', 'body');
  const hx = 0.3;
  const hy = 0.22;
  add([hx, hy, 0.08], [0.2, 0.16, 0.19], 'fur', 'head');
  add([hx + 0.14, hy - 0.05, 0.1], [0.08, 0.06, 0.08], 'white');
  catEye(add, [hx + 0.1, hy + 0.03, 0.2], 'closed');
  for (const s of [-1, 1]) add([hx - 0.06, hy + 0.17, 0.08 + s * 0.09], [0.05, 0.08, 0.035], 'fur', 'ear');
  const pts = [];
  for (let i = 0; i < 12; i++) {
    const t = i / 11;
    const a = Math.PI * (1.0 + 0.9 * t);
    pts.push([0.05 - 0.45 * Math.cos(a), 0.07, 0.24 - 0.12 * Math.sin(a), 0.06]);
  }
  chain(pts, 'fur', () => 'tail', (i) => (i % 3 === 2 ? 'stripe' : 'fur'));
  return parts;
}

function catFrames() {
  const r = (parts, opts) => render(parts, CAT_COLORS, catPaint, opts);
  const out = {};
  for (let f = 0; f < 6; f++) {
    const phase = (2 * Math.PI * f) / 6;
    out[`walk${f}`] = r(catQuad({ phase, stride: 0.14, lift: 0.07, bob: 0.012 * Math.cos(2 * phase), tail: [0.7, 0.2 + 0.04 * Math.sin(phase)] }));
  }
  for (let f = 0; f < 4; f++) {
    const phase = (2 * Math.PI * f) / 4;
    out[`run${f}`] = r(catQuad({ phase, stride: 0.24, lift: 0.1, runPairs: true, stretch: 0.08, bob: 0.04 * Math.sin(phase), tail: [0.15, 0.0] }));
  }
  out.sit = r(catSit({}));
  out.look0 = r(catSit({ front: true }), { yaw: -78 });
  out.look1 = r(catSit({ front: true, eyes: 'closed' }), { yaw: -78 });
  out.sleep0 = r(catSleep(0));
  out.sleep1 = r(catSleep(0.02));
  out.startle = r(catQuad({ arch: 1, eyes: 'wide', bristle: true, tail: [0.9, -0.1], headDx: 0.02 }), { yaw: -40 });
  out.hold0 = r(catQuad({ crouch: 1.2, legSpread: 0.12, eyes: 'closed', earsFlat: true, tail: [0.05, 0] }));
  out.hold1 = r(catQuad({ crouch: 1.3, legSpread: 0.14, eyes: 'closed', earsFlat: true, tail: [0.08, 0.02] }));
  out.crouch0 = r(catQuad({ crouch: 1, rump: 0.08, headDy: -0.02, tail: [0.08, 0.1] }));
  out.crouch1 = r(catQuad({ crouch: 1, rump: 0.12, headDy: -0.02, tail: [0.14, 0.18] }));
  out.leap = r(catQuad({ stretch: 0.25, frontReach: 0.32, backReach: 0.35, tail: [0.1, -0.05] }), { pivot: [0, 0.5, 0], at: [24, 30], spin: 12 });
  out.land = r(catQuad({ crouch: 0.6, rump: 0.2, frontReach: 0.18, headDy: -0.08, eyes: 'closed', tail: [0.5, 0.25] }));
  [70, 125, 180, 180].forEach((deg, i) => {
    const o = { crouch: 0.7, tail: [0.1, 0.3], eyes: i === 3 ? 'closed' : 'open', frontReach: i === 3 ? 0.08 : 0, backReach: i === 3 ? -0.08 : 0 };
    out[`roll${i}`] = r(catQuad(o), { pivot: [0, 0.32, 0], at: [24, 37], roll: deg });
  });
  out.wash0 = r(catSit({ wash: 0, headDy: -0.03, eyes: 'closed' }));
  out.wash1 = r(catSit({ wash: 0.06, headDy: -0.02, eyes: 'closed', tongue: true }));
  return out;
}

// ---- the monkey ------------------------------------------------------------------------------

const MONKEY_COLORS = {
  fur: [128, 84, 52], skin: [228, 188, 146], light: [244, 214, 178], dark: [70, 40, 24], black: [16, 16, 20],
  white: [240, 236, 230], yellow: [250, 216, 64], brown: [120, 84, 30],
};

function monkeyPaint(kind, q, color) {
  if (kind === 'muzzle') {
    if (q[2] > 0.04 && q[1] > -0.05 && q[1] < -0.025 && Math.abs(q[0]) < 0.07) return 'dark';
  } else if (kind === 'ear') {
    if (Math.hypot(q[0], q[1]) > 0.06) return 'fur';
  }
  return color;
}

// Head facing the viewer a little (the monkey is mostly seen from the front).
function monkeyHead(add, c, o = {}) {
  add(c, [0.24, 0.23, 0.22], 'fur', 'head');
  add([c[0] + 0.02, c[1] - 0.02, c[2] + 0.1], [0.18, 0.17, 0.14], 'skin', 'face');
  add([c[0] + 0.03, c[1] - 0.1, c[2] + 0.17], [0.12, 0.08, 0.08], 'light', 'muzzle');
  for (const s of [-1, 1]) {
    const e = [c[0] + 0.03 + s * 0.075, c[1] + 0.03, c[2] + 0.2];
    if (o.eyes === 'closed') add(e, [0.04, 0.012, 0.02], 'black', 'eyeClosed');
    else if (o.eyes === 'wide') {
      add(e, [0.05, 0.06, 0.03], 'white', 'eyeWide');
      add([e[0], e[1], e[2] + 0.02], [0.022, 0.026, 0.02], 'black', 'eye');
    } else add(e, [0.035, 0.045, 0.03], 'black', 'eye');
    add([c[0] + s * 0.25, c[1] + 0.0, c[2]], [0.04, 0.09, 0.09], 'skin', 'ear');
  }
  if (o.mouth) add([c[0] + 0.03, c[1] - 0.14, c[2] + 0.21], [0.035, 0.03, 0.02], 'black', 'mouth');
  if (o.brow) add([c[0] + 0.12, c[1] + 0.1, c[2] + 0.17], [0.05, 0.015, 0.02], 'dark');
}

// Hanging from the vine by one hand at the origin. o: { eyes, mouth, free: 'down'|'mouth'|
// 'out'|'head'|'vine', banana: 0..1, legs: 'dangle'|'tuck'|'splay', sag }.
function monkeyHang(o = {}) {
  const { parts, add, limb, chain } = builder();
  const sag = o.sag || 0;
  add([0, 0.0, 0], [0.08, 0.07, 0.08], 'skin', 'hand');
  limb([0, -0.04, 0], [-0.04, -0.44, 0.02], 0.065, 0.075, 'fur', 'arm', 6);
  const tc = [0.04, -0.78 - sag, 0];
  add(tc, [0.24, 0.32, 0.21], 'fur', 'body');
  add([tc[0] + 0.02, tc[1] - 0.02, 0.1], [0.15, 0.22, 0.13], 'skin');
  monkeyHead(add, [0.12, -0.43 - sag * 0.6, 0.06], o);
  const free = o.free || 'down';
  const shoulder = [0.22, -0.56 - sag, 0.05];
  const ends = {
    down: [0.3, -1.0, 0.06], mouth: [0.18, -0.58, 0.3], out: [0.62, -0.38, 0.06], head: [0.2, -0.16, 0.12],
    vine: [0.04, -0.02, 0.06],
  };
  const hand = ends[free];
  limb(shoulder, hand, 0.06, 0.06, 'fur', 'arm', 6);
  add(hand, [0.075, 0.065, 0.07], 'skin', 'hand');
  if (o.banana) {
    for (let k = 0; k < 6; k++) {
      const t = k / 5;
      add([hand[0] + 0.05 + 0.03 * Math.sin(Math.PI * t), hand[1] + 0.06 + 0.22 * t * o.banana, hand[2] + 0.04], [0.045, 0.045, 0.045],
        k === 5 ? 'brown' : 'yellow');
    }
  }
  const legs = o.legs || 'dangle';
  for (const s of [-1, 1]) {
    const hip = [tc[0] + s * 0.11, tc[1] - 0.22, 0.03];
    let knee = [hip[0] + s * 0.06, hip[1] - 0.25, 0.1];
    let foot = [hip[0] + s * 0.03, hip[1] - 0.48, 0.08];
    if (legs === 'tuck') {
      knee = [hip[0] + s * 0.14, hip[1] + 0.05, 0.22];
      foot = [hip[0] + s * 0.06, hip[1] - 0.1, 0.25];
    } else if (legs === 'splay') {
      knee = [hip[0] + s * 0.22, hip[1] - 0.18, 0.1];
      foot = [hip[0] + s * 0.34, hip[1] - 0.38, 0.08];
    }
    limb(hip, knee, 0.075, 0.065, 'fur', 'leg', 4);
    limb(knee, foot, 0.065, 0.06, 'fur', 'leg', 4);
    add([foot[0] + s * 0.02, foot[1] - 0.03, foot[2]], [0.08, 0.05, 0.06], 'skin', 'foot');
  }
  const pts = [];
  for (let i = 0; i < 16; i++) {
    const t = i / 15;
    const a = Math.PI * 1.7 * t * t;
    pts.push([tc[0] - 0.12 - 0.3 * t + 0.18 * Math.sin(a) * t, tc[1] - 0.2 - 0.5 * t + 0.25 * (1 - Math.cos(a)) * t, -0.18, 0.05]);
  }
  chain(pts, 'fur', () => 'tail');
  return parts;
}

// Curled up in a ball, for a somersault.
function monkeyBall() {
  const { parts, add, limb } = builder();
  add([0, 0, 0], [0.3, 0.3, 0.26], 'fur', 'body');
  monkeyHead(add, [0.2, 0.2, 0.08], {});
  for (const s of [-1, 1]) {
    limb([0.0, -0.15, s * 0.15], [0.25, -0.05, s * 0.2], 0.075, 0.065, 'fur', 'leg', 4);
    add([0.3, 0.0, s * 0.2], [0.07, 0.05, 0.06], 'skin', 'foot');
    limb([0.15, 0.05, s * 0.2], [0.3, -0.15, s * 0.22], 0.06, 0.06, 'fur', 'arm', 4);
  }
  const pts = [];
  for (let i = 0; i < 10; i++) {
    const t = i / 9;
    pts.push([-0.3 - 0.2 * t, -0.1 + 0.25 * Math.sin(Math.PI * t), -0.1, 0.05]);
  }
  pts.forEach((p) => add([p[0], p[1], p[2]], [p[3], p[3], p[3]], 'fur', 'tail'));
  return parts;
}

// Flying from one vine to the next, reaching for it.
function monkeyReach() {
  const { parts, add, limb } = builder();
  add([0, 0, 0], [0.32, 0.22, 0.2], 'fur', 'body');
  add([0.02, -0.06, 0.1], [0.22, 0.13, 0.12], 'skin');
  monkeyHead(add, [0.36, 0.14, 0.05], { mouth: true });
  limb([0.22, 0.1, 0.05], [0.62, 0.5, 0.05], 0.06, 0.06, 'fur', 'arm', 6);
  add([0.66, 0.55, 0.05], [0.075, 0.065, 0.07], 'skin', 'hand');
  limb([0.2, 0.05, -0.12], [0.45, -0.2, -0.12], 0.06, 0.06, 'fur', 'arm', 5);
  for (const s of [-1, 1]) {
    limb([-0.25, -0.05, s * 0.1], [-0.62, -0.15 + s * 0.06, s * 0.1], 0.075, 0.06, 'fur', 'leg', 6);
    add([-0.68, -0.15 + s * 0.06, s * 0.1], [0.07, 0.05, 0.06], 'skin', 'foot');
  }
  for (let i = 0; i < 10; i++) {
    const t = i / 9;
    add([-0.3 - 0.4 * t, 0.05 + 0.2 * Math.sin(Math.PI * t * 1.4), -0.15], [0.05, 0.05, 0.05], 'fur', 'tail');
  }
  return parts;
}

function monkeyFrames() {
  const r = (parts, opts) => render(parts, MONKEY_COLORS, monkeyPaint, opts);
  const hang = { pivot: [0, 0, 0], at: ANCHOR_HAND, yaw: -30, elev: 6 };
  const out = {};
  for (let i = 0; i < 9; i++) out[`hang${i}`] = r(monkeyHang({}), { ...hang, spin: (i - 4) * 10 });
  out.eat0 = r(monkeyHang({ free: 'mouth', banana: 1 }), hang);
  out.eat1 = r(monkeyHang({ free: 'mouth', banana: 0.6, mouth: true }), hang);
  out.toss = r(monkeyHang({ free: 'out' }), hang);
  for (let i = 0; i < 8; i++) out[`flip${i}`] = r(monkeyBall(), { pivot: [0, 0, 0], at: ANCHOR_MID, yaw: -25, spin: -i * 45 });
  out.scratch0 = r(monkeyHang({ free: 'head', brow: true }), hang);
  out.scratch1 = r(monkeyHang({ free: 'head', brow: true, sag: 0.02 }), { ...hang, spin: 3 });
  out.sleep0 = r(monkeyHang({ eyes: 'closed', sag: 0.04 }), hang);
  out.sleep1 = r(monkeyHang({ eyes: 'closed', sag: 0.06 }), hang);
  out.startle = r(monkeyHang({ eyes: 'wide', mouth: true, legs: 'splay', free: 'out' }), { ...hang, yaw: -70 });
  out.hold0 = r(monkeyHang({ free: 'vine', legs: 'tuck', eyes: 'closed' }), hang);
  out.hold1 = r(monkeyHang({ free: 'vine', legs: 'tuck', eyes: 'closed', sag: 0.02 }), hang);
  out.reach = r(monkeyReach(), { pivot: [0, 0, 0], at: ANCHOR_MID, yaw: -25 });
  return out;
}

// ---- props, drawn pixel by pixel ----------------------------------------------------------------

function blank() {
  return new Array(SPRITE * SPRITE).fill(null);
}

function put(px, x, y, c) {
  const xi = Math.round(x);
  const yi = Math.round(y);
  if (xi >= 0 && yi >= 0 && xi < SPRITE && yi < SPRITE) px[yi * SPRITE + xi] = c;
}

// Fills where inside(x, y) (pixel centres relative to the middle), with colorAt(x, y), then outlines.
function shape(inside, colorAt) {
  const px = blank();
  for (let j = 0; j < SPRITE; j++) {
    for (let i = 0; i < SPRITE; i++) {
      const x = i + 0.5 - ANCHOR_MID[0];
      const y = j + 0.5 - ANCHOR_MID[1];
      if (inside(x, y)) px[j * SPRITE + i] = colorAt(x, y);
    }
  }
  return outline(px, new Float64Array(SPRITE * SPRITE));
}

const rot = (x, y, deg) => {
  const a = deg * DEG;
  return [x * Math.cos(a) + y * Math.sin(a), -x * Math.sin(a) + y * Math.cos(a)];
};

// A dented metal rubbish bin, open at the top, standing on the ground line.
function bin() {
  return shape((x, y) => {
    const top = -4;
    const bottom = 21;
    if (y < top - 3 || y > bottom) return false;
    const halfW = y < top ? 12 : 10.5 - (y - top) * 0.06;
    return Math.abs(x) <= halfW && !(y < top - 1 && Math.abs(x) < 9 && y > top - 3);
  }, (x, y) => {
    if (y < -4) return y < -6 ? [170, 176, 184] : [40, 42, 48];  // rim and the dark opening
    const ribs = Math.abs(((x + 12) % 5) - 2.5) < 0.6;
    const shade = x < -6 ? 0.75 : x > 6 ? 0.85 : 1;
    const base = ribs ? [112, 118, 126] : [146, 152, 160];
    if (y > 17) return [96, 100, 108];
    return base.map((v) => Math.round(v * shade));
  });
}

function can(deg) {
  return shape((x, y) => {
    const [u, v] = rot(x, y, deg);
    return Math.abs(u) <= 3 && Math.abs(v) <= 5;
  }, (x, y) => {
    const [u, v] = rot(x, y, deg);
    if (Math.abs(v) > 4.2) return [190, 194, 200];
    if (Math.abs(v - 0.5) < 1) return [240, 240, 240];
    return u > 1.5 ? [170, 30, 36] : [220, 44, 52];
  });
}

function fishBone() {
  return shape((x, y) => {
    if (x >= 4 && x <= 9 && Math.abs(y) <= (9 - x) * 0.8 + 0.6) return true;      // head
    if (x >= -6 && x < 4 && Math.abs(y) < 0.8) return true;                         // spine
    if (x >= -6 && x < 4 && Math.round(x) % 2 === 0 && Math.abs(y) <= 3) return true;  // ribs
    if (x < -6 && x > -10 && Math.abs(y) <= (-6 - x) * 0.9) return true;            // tail
    return false;
  }, (x) => (x >= 4 ? [214, 214, 206] : [236, 236, 228]));
}

function butterfly(open) {
  return shape((x, y) => {
    if (Math.abs(x) < 0.8 && Math.abs(y) < 4) return true;
    const w = open ? 1 : 0.4;
    return Math.hypot(Math.abs(x) / (5 * w) - 0.6, (y + 1.5) / 3.6) < 0.75 || Math.hypot(Math.abs(x) / (4 * w) - 0.6, (y - 2.2) / 2.4) < 0.7;
  }, (x, y) => {
    if (Math.abs(x) < 0.8) return [40, 30, 30];
    return Math.hypot(Math.abs(x) - (open ? 3 : 1.2), y + 1.5) < 1.2 ? [255, 240, 120] : [250, 140, 30];
  });
}

function laserDot() {
  const px = blank();
  for (let j = -3; j <= 3; j++) {
    for (let i = -3; i <= 3; i++) {
      const d = Math.hypot(i, j);
      if (d <= 1.2) put(px, ANCHOR_MID[0] + i, ANCHOR_MID[1] + j, [255, 60, 60]);
      else if (d <= 2.4) put(px, ANCHOR_MID[0] + i, ANCHOR_MID[1] + j, [200, 30, 50]);
      else if (d <= 3.2) put(px, ANCHOR_MID[0] + i, ANCHOR_MID[1] + j, [96, 16, 28]);
    }
  }
  return px;
}

function banana() {
  return shape((x, y) => {
    const t = (x + 8) / 16;
    if (t < 0 || t > 1) return false;
    const mid = 3 - 6 * Math.sin(Math.PI * t) * 0.5;
    return Math.abs(y - mid) <= 1.8 * Math.sin(Math.PI * Math.min(1, t * 1.1)) + 0.6;
  }, (x) => (x > 6.5 ? [110, 80, 30] : [250, 216, 64]));
}

function peel(deg) {
  return shape((x, y) => {
    const [u, v] = rot(x, y, deg);
    if (Math.abs(u) <= 1.4 && v >= -1 && v <= 3) return true;  // the stem end
    for (const a of [-50, 0, 50]) {
      const [p, q] = rot(u, v + 1, a);
      if (Math.abs(p) <= 1.5 && q >= -8 && q <= 0) return true;
    }
    return false;
  }, (x, y) => {
    const [, v] = rot(x, y, deg);
    return v > 1.5 ? [110, 80, 30] : [246, 206, 56];
  });
}

// A pixel glyph from rows of '#' and '.', enlarged `k` times, centred.
function glyph(rows, k, color) {
  const px = blank();
  const h = rows.length * k;
  const w = rows[0].length * k;
  rows.forEach((row, y) => [...row].forEach((ch, x) => {
    if (ch !== '#') return;
    for (let a = 0; a < k; a++) {
      for (let b = 0; b < k; b++) put(px, ANCHOR_MID[0] - w / 2 + x * k + b, ANCHOR_MID[1] - h / 2 + y * k + a, color);
    }
  }));
  return outline(px, new Float64Array(SPRITE * SPRITE));
}

const Z = ['#####', '...#.', '..#..', '.#...', '#####'];
const BANG = ['##', '##', '##', '##', '##', '..', '##'];
const HUH = ['.###.', '#...#', '...#.', '..#..', '..#..', '.....', '..#..'];

function props() {
  const z = [215, 232, 255];
  return {
    zzz0: glyph(Z, 1, z), zzz1: glyph(Z, 2, z), zzz2: glyph(Z, 3, z),
    bang: glyph(BANG, 2, [255, 214, 40]), huh: glyph(HUH, 2, [255, 255, 255]),
    bin: bin(), can0: can(0), can1: can(45), can2: can(90), can3: can(135), bone: fishBone(),
    fly0: butterfly(true), fly1: butterfly(false), dot: laserDot(),
    banana: banana(), peel0: peel(0), peel1: peel(90), peel2: peel(180), peel3: peel(270),
  };
}

// ---- output ------------------------------------------------------------------------------------

const MAKERS = { raccoon: raccoonFrames, cat: catFrames, monkey: monkeyFrames };

// The frames of `animal` as RGB565 (0: see-through), in FRAMES order.
export function critterFrames(animal) {
  const made = { ...MAKERS[animal](), ...props() };
  return FRAMES[animal].map((name) => {
    const f = made[name];
    if (!f) throw new Error(`${animal}: no frame "${name}"`);
    return f.map((c) => {
      if (!c) return 0;
      const v = rgb565(...c);
      return v === 0 ? 0x0821 : v;  // black stays visible
    });
  });
}

export function makeCritter(animal) {
  return encodeAnimation({ width: SPRITE, height: SPRITE, frameMs: 100, frames: critterFrames(animal) });
}

// Every frame side by side, `k` times enlarged, on a dark grey background, with its index.
function contactSheet(frames, k = 4, cols = 8) {
  const cell = SPRITE * k + 4;
  const rows = Math.ceil(frames.length / cols);
  const w = cols * cell;
  const h = rows * cell;
  const rgba = new Uint8Array(w * h * 4);
  for (let i = 0; i < w * h; i++) rgba.set([46, 52, 60, 255], i * 4);
  frames.forEach((f, n) => {
    const ox = (n % cols) * cell + 2;
    const oy = Math.floor(n / cols) * cell + 2;
    for (let y = 0; y < SPRITE * k; y++) {
      for (let x = 0; x < SPRITE * k; x++) {
        const c = f[Math.floor(y / k) * SPRITE + Math.floor(x / k)];
        const o = ((oy + y) * w + ox + x) * 4;
        if (c) rgba.set([((c >> 11) & 31) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3, 255], o);
        else if ((Math.floor(x / k) + Math.floor(y / k)) % 2) rgba.set([56, 62, 70, 255], o);
      }
    }
  });
  return encodePng(w, h, rgba);
}

if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  const root = join(dirname(fileURLToPath(import.meta.url)), '..');
  const sheet = (process.argv.find((a) => a.startsWith('--sheet=')) || '').slice(8);
  const only = process.argv.slice(2).filter((a) => !a.startsWith('--'));
  for (const animal of Object.keys(FRAMES)) {
    if (only.length && !only.includes(animal)) continue;
    const frames = critterFrames(animal);
    const bytes = encodeAnimation({ width: SPRITE, height: SPRITE, frameMs: 100, frames });
    const anim = decodeAnimation(bytes);
    const file = join(root, 'assets', 'critters', `${animal}.anim`);
    await mkdir(dirname(file), { recursive: true });
    await writeFile(file, bytes);
    console.log(`${file}: ${bytes.length} bytes, ${anim.frameCount} frames, ${anim.palette.length} colours`);
    if (sheet) {
      await mkdir(sheet, { recursive: true });
      await writeFile(join(sheet, `${animal}.png`), contactSheet(frames));
    }
  }
}
