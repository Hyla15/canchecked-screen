// The animals that live on a page's background (display.json page "background": { "animal":
// "raccoon" | "cat" | "monkey" }): where they go, what they do and when, and which parts of the
// screen change from one step to the next. Nothing is drawn here: critterSprites() says which
// frame goes where (frames: model/critter_frames.js), the page (pages/background_view.js) and
// the firmware (lib/dashcore critters.cpp, the same rules) draw them. Tested with node:
// test/js/critters.test.mjs.
//
// The raccoon and the cat walk along the bottom edge of the screen (on a round screen they follow
// the circle, turned with it); the monkey hangs from a vine across the top. Each takes the spots
// where the page has the most free room (the rectangles in `occupied`): it may walk behind an
// item, the screen then draws the item over it. Most of the time the animal is calm (walking,
// sitting, looking around); every 20 to 60 seconds it does something funny. It reacts to the
// car (carMood): engine off or idling, it dozes off; high revs, it holds on tight or runs; when
// the shift light flashes it is startled.
//
// One step is TICK_MS. Everything is decided with a small random generator from `seed`, so a
// run can be repeated (the tests do).

import { ANCHOR_FEET, ANCHOR_HAND, ANCHOR_MID, FRAMES, SCALE, SPRITE, hangFrame, sizeScale } from './critter_frames.js';

export const TICK_MS = 100;
export const JOKE_TICKS = [200, 600];       // a joke every 20 to 60 s
export const FIRST_JOKE_TICKS = [40, 90];   // the first one soon after the page appears
export const DOZE_TICKS = 30;               // engine off or idling this long: the animal dozes off
export const STARTLE_TICKS = 10;            // startled at least this long
export const MAX_PROPS = 10;

const DEG = Math.PI / 180;
const GROUND_DEG = { raccoon: 44, cat: 62 };  // how far up the circle each walks
const BIN_DEG = 22;                           // the rubbish bin stands at most this far up
const SPEED = { sneak: 3, walk: 4, run: 9 };
const GAITS = {
  walk: ['walk0', 'walk1', 'walk2', 'walk3', 'walk4', 'walk5'],
  sneak: ['sneak0', 'sneak1', 'sneak2', 'sneak3', 'sneak4', 'sneak5'],
  run: ['run0', 'run1', 'run2', 'run3'],
};
const HANG_DROP = (ANCHOR_MID[1] - ANCHOR_HAND[1]) * SCALE;  // hand to the middle of a hanging monkey
const BIN_TOP = 54;    // the opening of the rubbish bin above the ground
const PEEK_RISE = 32;  // a peeking raccoon sits this much higher, behind the bin's front
const SITTING = new Set(['sit', 'look0', 'look1', 'startle', 'wash0', 'wash1', 'peek0', 'peek1']);

// ---- the random generator (xorshift32) ----------------------------------------------------

function next(st) {
  let x = st.seed >>> 0;
  x ^= x << 13; x >>>= 0;
  x ^= x >>> 17;
  x ^= x << 5; x >>>= 0;
  st.seed = x || 1;
  return st.seed;
}
const rand = (st, lo, hi) => lo + (next(st) % (hi - lo + 1));  // lo..hi, whole numbers
const chance = (st, pct) => next(st) % 100 < pct;
// One of `jokes` at random, never the last one twice in a row.
function pickJoke(st, jokes) {
  let i = next(st) % jokes.length;
  if (jokes[i] === st.lastJoke) i = (i + 1) % jokes.length;
  st.lastJoke = jokes[i];
  return st.lastJoke;
}
const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));

// ---- where things are ---------------------------------------------------------------------

// The animal's world: the screen as it sees it, `k` times smaller for an animal `k` times larger
// than the default (sizeScale / SCALE).
function worldOf(screen, k = 1) {
  const w = (screen && screen.w > 0 ? screen.w : 466) / k;
  const h = (screen && screen.h > 0 ? screen.h : 466) / k;
  const round = !screen || screen.round !== false;
  const R = Math.min(w, h) / 2;
  return { w, h, round, cx: w / 2, cy: h / 2, R, ground: R - 6 };
}

// The ground at `p` pixels from the bottom middle (positive: to the right): the point, the
// way the animal is turned there (degrees, clockwise) and the "up" direction.
export function groundAt(W, p) {
  if (W.round) {
    const a = p / W.ground;
    const s = Math.sin(a);
    const c = Math.cos(a);
    return { x: W.cx + W.ground * s, y: W.cy + W.ground * c, angle: -a / DEG, ux: -s, uy: -c };
  }
  return { x: W.cx + p, y: W.h - 6, angle: 0, ux: 0, uy: -1 };
}

// Where along the ground a point lies (for things that fell down).
function groundParam(W, x, y) {
  return W.round ? Math.atan2(x - W.cx, y - W.cy) * W.ground : x - W.cx;
}

function groundRange(st) {
  const W = st.W;
  return W.round ? W.ground * GROUND_DEG[st.animal] * DEG : Math.max(0, W.w / 2 - 56);
}

// The monkey's vine: from the edge on the left to the edge on the right at height `top`,
// sagging in the middle (a quadratic curve).
function vineOf(W, top) {
  let x0 = 8;
  let x1 = W.w - 8;
  if (W.round) {
    const dy = W.cy - top;
    const dx = Math.sqrt(Math.max(0, W.R * W.R - dy * dy)) - 4;
    x0 = W.cx - dx;
    x1 = W.cx + dx;
  }
  return { x0, x1, y: top, sag: clamp((x1 - x0) * 0.1, 14, 40) };
}

export function vineAt(V, u) {
  return { x: V.x0 + (V.x1 - V.x0) * u, y: V.y + 4 * V.sag * u * (1 - u) };
}

const VINE_U = [0.14, 0.86];

function overlapArea(r, rects) {
  let sum = 0;
  for (const o of rects) {
    const w = Math.min(r.x + r.w, o.x + o.w) - Math.max(r.x, o.x);
    const h = Math.min(r.y + r.h, o.y + o.h) - Math.max(r.y, o.y);
    if (w > 0 && h > 0) sum += w * h;
  }
  return sum;
}

// The room an animal takes at a spot, roughly, to find free spots.
function groundBox(W, p) {
  const g = groundAt(W, p);
  return { x: g.x + g.ux * 28 - 36, y: g.y + g.uy * 28 - 30, w: 72, h: 60 };
}

function hangBox(V, u) {
  const v = vineAt(V, u);
  return { x: v.x - 28, y: v.y - 4, w: 56, h: 92 };
}

// A spot along the ground (or the vine) at least `away` from `from`, among those with the most
// free room.
function pickSpot(st, from, away) {
  const cands = [];
  if (st.animal === 'monkey') {
    for (let u = VINE_U[0]; u <= VINE_U[1] + 1e-9; u += 0.04) {
      if (Math.abs(u - from) * (st.vine.x1 - st.vine.x0) >= away) cands.push([u, overlapArea(hangBox(st.vine, u), st.occupied)]);
    }
  } else {
    const range = groundRange(st);
    for (let p = -range; p <= range + 1e-9; p += 10) {
      if (Math.abs(p - from) >= away) cands.push([p, overlapArea(groundBox(st.W, p), st.occupied)]);
    }
  }
  if (!cands.length) return from;
  const best = Math.min(...cands.map((c) => c[1]));
  const good = cands.filter((c) => c[1] <= best + 600);
  return good[next(st) % good.length][0];
}

function chooseVine(W, occupied) {
  let best = null;
  for (let top = Math.round(W.R * 0.22); top <= Math.round(W.R * 0.5); top += 8) {
    const V = vineOf(W, top);
    let score = 0;
    for (let u = VINE_U[0]; u <= VINE_U[1] + 1e-9; u += 0.08) score += overlapArea(hangBox(V, u), occupied);
    if (!best || score < best.score - 1) best = { V, score };
  }
  return best.V;
}

// ---- the car ------------------------------------------------------------------------------

// What the animals react to, from the engine speed (rpm; null or 0: off), the road speed (km/h
// or null) and whether the shift light flashes.
export function carMood({ rpm = null, speed = null, flash = false } = {}, { idleRpm = 1200, highRpm = 6000 } = {}) {
  const on = rpm !== null && rpm > 0;
  const idle = on && rpm < idleRpm && !(speed !== null && speed >= 3);
  return { engine: !on ? 'off' : idle ? 'idle' : 'run', high: on && rpm >= highRpm, flash: !!flash };
}

// ---- the animal ---------------------------------------------------------------------------

// A new animal on a screen ({ w, h, round }), with the page's items as `occupied` rectangles
// ({ x, y, w, h }) and, optionally, the tight box of every frame (`boxes[frame]` = [x0, y0, x1,
// y1] in sprite pixels, from the frames themselves) to know which part of the screen changes.
// `size` 1 to 5 (critter_frames.js SIZE_SCALES): the whole animal world grows with it.
export function createCritter({ animal, screen, occupied = [], seed = 1, boxes = null, size = 3 }) {
  if (!FRAMES[animal]) throw new Error(`no animal "${animal}"`);
  const k = sizeScale(size) / SCALE;
  const W = worldOf(screen, k);
  const st = {
    animal, W, k, occupied: scaled(occupied, k), seed: (seed >>> 0) || 1, boxes,
    index: new Map(FRAMES[animal].map((n, i) => [n, i])),
    t: 0, queue: [], cur: null, props: [], want: 'normal', quiet: 0, startleUntil: 0,
    nextJoke: 0, lastJoke: '', propSeq: 0,
    a: { p: 0, u: 0.5, lift: 0, face: 1, frame: 'sit', lean: 0, behind: false, hidden: false, air: null, over: null, carry: null, gait: 0 },
  };
  st.nextJoke = rand(st, FIRST_JOKE_TICKS[0], FIRST_JOKE_TICKS[1]);
  if (animal === 'monkey') {
    st.vine = chooseVine(W, st.occupied);
    st.a.frame = 'hang';
    st.a.u = pickSpot(st, -1, 0);
  } else {
    st.a.p = pickSpot(st, 1e9, 0);
    st.a.face = st.a.p > 0 ? -1 : 1;
    if (animal === 'raccoon') {
      // The bin stands near the bottom, where the ground is nearly level.
      const level = W.round ? Math.min(groundRange(st) - 30, W.ground * BIN_DEG * DEG) : groundRange(st) - 30;
      st.bin = { p: clamp(pickSpot(st, st.a.p, Math.min(90, level)), -level, level) };
    }
  }
  return st;
}

// The page's items moved: the animal looks for spots among the new ones from now on.
export function setOccupied(st, occupied) {
  st.occupied = scaled(occupied, st.k);
}

// Screen rectangles into the animal's world.
function scaled(rects, k) {
  return rects.filter((r) => r && r.w > 0 && r.h > 0).map((r) => (k === 1 ? r : { x: r.x / k, y: r.y / k, w: r.w / k, h: r.h / k }));
}

// The car's state decides what the animal wants to do; null: just the calm life (previews).
function wantOf(st, car) {
  if (!car) return 'normal';
  if (car.flash) st.startleUntil = st.t + STARTLE_TICKS;
  if (st.t < st.startleUntil) return 'startle';
  if (car.high) return 'hold';
  if (car.engine === 'off' || car.engine === 'idle') {
    st.quiet++;
    if (st.quiet >= DOZE_TICKS || st.want === 'doze') return 'doze';
  } else {
    st.quiet = 0;
  }
  return 'normal';
}

const locked = (st) => (st.cur && st.cur.lock) || (!st.cur && st.queue.length && st.queue[0].lock);

// One step (TICK_MS) further. `car`: carMood(), or null.
export function stepCritter(st, car = null) {
  st.t++;
  const want = wantOf(st, car);
  if (want !== st.want && !locked(st)) changeWant(st, want);
  for (let guard = 0; guard < 24; guard++) {
    if (!st.cur) {
      if (!st.queue.length) plan(st);
      st.cur = st.queue.shift();
      st.cur.k = 0;
      startStep(st, st.cur);
    }
    const used = runStep(st, st.cur);
    if (st.cur.done) st.cur = null;
    if (used) break;
  }
  stepProps(st);
}

function changeWant(st, want) {
  const from = st.want;
  st.want = want;
  st.queue = [];
  st.cur = null;
  const a = st.a;
  a.over = null;
  a.lift = 0;
  a.behind = false;
  a.hidden = false;
  if (a.carry) a.carry = null;
  for (const p of st.props) {
    if (p.kind === 'fly') p.mode = 'escape';
    if (p.kind === 'dot') p.gone = true;
  }
  st.props = st.props.filter((p) => !p.gone);
  if (st.nextJoke === Infinity) event(st, 'joke');  // it was in a joke: another one later
  if (from === 'doze' && want === 'normal') {
    if (st.animal === 'monkey') push(st, hold(['hang'], 1, 14, { swing: 8 }));
    else push(st, hold(['look1'], 1, 3), hold(['look0'], 1, 8), hold(['sit'], 1, 6));
  }
}

// ---- steps --------------------------------------------------------------------------------

const push = (st, ...steps) => st.queue.push(...steps);
const go = (to, gait, extra = {}) => ({ op: 'go', to, gait, speed: SPEED[gait] || 3, ...extra });
const hold = (frames, every, ticks, extra = {}) => ({ op: 'hold', frames, every, ticks, ...extra });
const jump = (to, height, ticks, frame, extra = {}) => ({ op: 'jump', to, height, ticks, frame, lock: true, ...extra });
const leap = (to, height, ticks, frames, extra = {}) => ({ op: 'leap', to, height, ticks, frames, lock: true, ...extra });
const ev = (name, arg, extra = {}) => ({ op: 'ev', name, arg, ...extra });
const face = (dir) => ({ op: 'face', dir });

function startStep(st, s) {
  const a = st.a;
  a.over = s.over || null;
  a.lift = s.lift || 0;
  if (s.op === 'jump') s.from = a.p;
  if (s.op === 'leap') s.from = a.u;
}

// Runs one tick of step `s`; true when it used the tick (instant steps do not).
function runStep(st, s) {
  const a = st.a;
  switch (s.op) {
    case 'go': {
      const monkey = st.animal === 'monkey';
      const scale = monkey ? 1 / (st.vine.x1 - st.vine.x0) : 1;
      const at = monkey ? a.u : a.p;
      const d = s.to - at;
      const stepLen = s.speed * scale;
      if (Math.abs(d) > 1e-9) a.face = d > 0 ? 1 : -1;
      const nextAt = Math.abs(d) <= stepLen ? s.to : at + Math.sign(d) * stepLen;
      if (monkey) {
        a.u = nextAt;
        a.lean = -a.face * 12 + 14 * Math.sin((2 * Math.PI * s.k) / 10);
        a.frame = 'hang';
      } else {
        a.p = nextAt;
        const frames = GAITS[s.gait];
        a.frame = frames[a.gait++ % frames.length];
      }
      s.k++;
      if (nextAt === s.to) s.done = true;
      return true;
    }
    case 'hold': {
      if (s.frames) a.frame = s.frames[Math.floor(s.k / s.every) % s.frames.length];
      a.hidden = a.frame === null;
      if (s.swing !== undefined) a.lean = s.swing * Math.cos((2 * Math.PI * s.k) / 14) * (1 - s.k / Math.max(1, s.ticks));
      else if (a.frame === 'hang') a.lean = 0;
      if (s.zzz && s.k % s.zzz === 0) spawnZzz(st);
      s.k++;
      if (s.ticks >= 0 && s.k >= s.ticks) s.done = true;
      return true;
    }
    case 'jump': {
      s.k++;
      const f = s.k / s.ticks;
      a.p = s.from + (s.to - s.from) * f;
      if (s.to !== s.from) a.face = s.to > s.from ? 1 : -1;
      a.lift = s.height * 4 * f * (1 - f);
      a.frame = s.frame;
      if (s.k >= s.ticks) {
        a.lift = 0;
        s.done = true;
      }
      return true;
    }
    case 'leap': {
      s.k++;
      const f = s.k / s.ticks;
      const p0 = vineAt(st.vine, s.from);
      const p1 = vineAt(st.vine, s.to);
      if (s.to !== s.from) a.face = s.to > s.from ? 1 : -1;
      a.air = {
        x: p0.x + (p1.x - p0.x) * f,
        y: p0.y + (p1.y - p0.y) * f + HANG_DROP - s.height * 4 * f * (1 - f),
      };
      a.frame = s.frames[Math.floor((s.k - 1) / (s.every || 1)) % s.frames.length];
      if (s.k >= s.ticks) {
        a.air = null;
        a.u = s.to;
        a.frame = 'hang';
        s.done = true;
      }
      return true;
    }
    case 'face':
      if (s.dir) a.face = s.dir;
      s.done = true;
      return false;
    case 'ev':
      event(st, s.name, s.arg);
      s.done = true;
      return false;
    default:
      s.done = true;
      return false;
  }
}

function event(st, name, arg) {
  const a = st.a;
  switch (name) {
    case 'behind': a.behind = arg; break;
    case 'joke': st.nextJoke = st.t + rand(st, JOKE_TICKS[0], JOKE_TICKS[1]); break;
    case 'toss': toss(st, arg); break;
    case 'take': {
      const p = st.props.find((q) => q.id === arg);
      if (p) {
        st.props = st.props.filter((q) => q !== p);
        a.carry = p.restFrame;
      }
      break;
    }
    case 'eat': a.carry = null; break;
    case 'butterfly': spawnButterfly(st, arg); break;
    case 'flyOff':
      for (const p of st.props) if (p.kind === 'fly') { p.mode = 'escape'; p.k = 0; }
      break;
    case 'dot':
      if (arg === null) st.props = st.props.filter((p) => p.kind !== 'dot');
      else {
        const dot = st.props.find((p) => p.kind === 'dot');
        if (dot) dot.to = arg;
        else addProp(st, { kind: 'dot', p: arg, to: arg, frame: 'dot' });
      }
      break;
    default: break;
  }
}

// ---- what the animal does -----------------------------------------------------------------

function plan(st) {
  if (st.animal === 'monkey') planMonkey(st);
  else planGround(st);
}

function planGround(st) {
  const a = st.a;
  const range = groundRange(st);
  switch (st.want) {
    case 'startle':
      push(st, hold(['startle'], 1, STARTLE_TICKS, { over: 'bang' }));
      return;
    case 'hold':
      if (chance(st, 40)) push(st, go(pickSpot(st, a.p, 60), 'run'));
      push(st, hold(['hold0', 'hold1'], 2, 20));
      return;
    case 'doze': {
      if (overlapArea(groundBox(st.W, a.p), st.occupied) > 1500 && a.frame !== 'sleep0' && a.frame !== 'sleep1') {
        push(st, go(pickSpot(st, a.p, 0), 'walk'));
      }
      push(st, hold(['sleep0', 'sleep1'], 10, 100, { zzz: 14 }));
      return;
    }
    default: break;
  }
  if (st.t >= st.nextJoke) {
    st.nextJoke = Infinity;
    const pick = pickJoke(st, st.animal === 'raccoon'
      ? ['bin', st.props.some(stealable(st)) ? 'steal' : 'bin']
      : ['butterfly', 'laser', 'roll', 'sleep']);
    JOKES[pick](st, range);
    push(st, ev('joke'));
    return;
  }
  // Calm: on to a spot with room, then a while sitting, looking around or washing.
  const gait = st.animal === 'raccoon' && chance(st, 50) ? 'sneak' : 'walk';
  push(st, go(pickSpot(st, a.p, 50), gait));
  const r = next(st) % 100;
  if (st.animal === 'cat' && r < 30) {
    push(st, hold(['sit'], 1, 6), hold(['wash0', 'wash1'], 3, rand(st, 18, 36)), hold(['sit'], 1, 8));
  } else if (r < 85) {
    push(st, hold(['sit'], 1, rand(st, 10, 25)), hold(['look0'], 1, rand(st, 6, 12)), hold(['look1'], 1, 2),
      hold(['look0'], 1, rand(st, 4, 8)), hold(['sit'], 1, rand(st, 8, 20)));
  }
}

const stealable = (st) => {
  const range = groundRange(st);
  return (p) => p.rest && (p.kind === 'can' || p.kind === 'bone') && Math.abs(p.p) <= range - 24;
};

const JOKES = {
  // The raccoon dives into the rubbish bin, throws out a can and a fish bone, peeks over the rim
  // and climbs out.
  bin(st, range) {
    const a = st.a;
    const b = st.bin.p;
    const side = a.p < b ? -1 : 1;
    const start = clamp(b + side * 44, -range, range);
    const out = clamp(b + (chance(st, 50) ? side : -side) * 48, -range, range);
    push(st, go(start, 'sneak'), face(-side),
      hold(['look0'], 1, 6), hold(['look1'], 1, 2), hold(['look0'], 1, 4), hold(['sit'], 1, 4),
      jump(b, 36, 5, 'dive0'),
      ev('behind', true, { lock: true }), hold(['dive1'], 1, 6, { lock: true }), hold([null], 1, 6, { lock: true }),
      ev('toss', 'can', { lock: true }), hold([null], 1, 6, { lock: true }),
      ev('toss', 'bone', { lock: true }), hold([null], 1, 7, { lock: true }),
      ev('toss', 'can', { lock: true }), hold([null], 1, 8, { lock: true }),
      hold(['peek0'], 1, 10, { lift: PEEK_RISE, lock: true }), hold(['peek1'], 1, 6, { lift: PEEK_RISE, lock: true }),
      hold(['peek0'], 1, 6, { lift: PEEK_RISE, lock: true }), hold(['peek1'], 1, 4, { lift: PEEK_RISE, lock: true }),
      ev('behind', false, { lock: true }),
      jump(out, 34, 5, 'run1'), hold(['sit'], 1, 10));
  },
  // It sneaks up on something lying around, looks whether anyone sees it, takes it and runs off.
  steal(st, range) {
    const a = st.a;
    const prop = st.props.find(stealable(st));
    const side = a.p < prop.p ? -1 : 1;
    const away = clamp(prop.p + side * 130, -range, range);
    push(st, go(clamp(prop.p + side * 70, -range, range), 'sneak'), face(-side),
      hold(['look0'], 1, 6), hold(['look1'], 1, 2), hold(['look0'], 1, 6), hold(['sit'], 1, 3),
      go(clamp(prop.p + side * 22, -range, range), 'sneak', { speed: 2 }), face(-side), hold(['sit'], 1, 3),
      ev('take', prop.id), face(side), go(away, 'run'), hold(['sit'], 1, 8), ev('eat'),
      hold(['look0'], 1, 8), hold(['sit'], 1, 10));
  },
  // A butterfly comes by; the cat crouches, wiggles, leaps ... and misses.
  butterfly(st, range) {
    const a = st.a;
    let dir = a.face;
    if (Math.abs(a.p + dir * 60) > range) dir = -dir;
    const hit = clamp(a.p + dir * 60, -range, range);
    push(st, face(dir), ev('butterfly', { p: hit, dir }), hold(['sit'], 1, 12), hold(['look0'], 1, 10), hold(['sit'], 1, 8),
      face(dir), hold(['crouch0', 'crouch1'], 2, 14), ev('flyOff'), jump(hit, 78, 7, 'leap'), hold(['land'], 1, 3),
      hold(['sit'], 1, 6), hold(['look0'], 1, 12), hold(['look1'], 1, 2), hold(['look0'], 1, 6), hold(['sit'], 1, 6));
  },
  // A laser dot: three pounces, three misses.
  laser(st, range) {
    const a = st.a;
    let at = a.p;
    let dir = a.face;
    const targets = [];
    for (let i = 0; i < 4; i++) {
      let to = at + dir * rand(st, 50, 85);
      if (Math.abs(to) > range - 10) {
        dir = -dir;
        to = at + dir * rand(st, 50, 85);
      }
      to = clamp(to, -range, range);
      targets.push(to);
      at = to;
      if (chance(st, 40)) dir = -dir;
    }
    push(st, ev('dot', targets[0]), hold(['sit'], 1, 4), hold(['look0'], 1, 6), face(Math.sign(targets[0] - a.p) || 1),
      hold(['crouch0', 'crouch1'], 2, 8));
    for (let i = 0; i < 3; i++) {
      push(st, ev('dot', targets[i + 1]), jump(targets[i], 40, 6, 'leap'), hold(['land'], 1, 2),
        face(Math.sign(targets[i + 1] - targets[i]) || 1), hold(['crouch0', 'crouch1'], 2, 6));
    }
    push(st, ev('dot', null), hold(['sit'], 1, 6), hold(['look0'], 1, 10), hold(['look1'], 1, 2), hold(['look0'], 1, 6),
      hold(['sit'], 1, 6));
  },
  roll(st) {
    const seq = ['roll0', 'roll1', 'roll2', 'roll3', 'roll2', 'roll1'];
    push(st, hold(['crouch0'], 1, 3), hold(seq, 3, seq.length * 3 * 2), hold(['roll0'], 1, 4), hold(['land'], 1, 3),
      hold(['sit'], 1, 8), hold(['wash0', 'wash1'], 3, 12), hold(['sit'], 1, 6));
  },
  // Curls up for a nap.
  sleep(st) {
    push(st, hold(['sit'], 1, 6), hold(['sleep0', 'sleep1'], 8, rand(st, 80, 140), { zzz: 14 }),
      hold(['look1'], 1, 4), hold(['look0'], 1, 6), hold(['sit'], 1, 6));
  },
};

const MONKEY_JOKES = {
  // Eats a banana and throws the peel away (it lands on the bottom edge).
  banana(st) {
    push(st, hold(['hang'], 1, 6), hold(['eat0', 'eat1'], 4, rand(st, 28, 40)), hold(['toss'], 1, 2), ev('toss', 'peel'),
      hold(['toss'], 1, 4), hold(['hang'], 1, 14, { swing: 10 }));
  },
  // Swings up, lets go, a somersault, and catches the vine further on.
  flip(st) {
    const a = st.a;
    const dir = a.u < 0.5 ? 1 : -1;
    const to = clamp(a.u + dir * 0.24, VINE_U[0], VINE_U[1]);
    push(st, face(dir), hold(['hang'], 1, 10, { swing: -dir * 22 }),
      leap(to, 46, 12, ['flip0', 'flip1', 'flip2', 'flip3', 'flip4', 'flip5', 'flip6', 'flip7']),
      hold(['hang'], 1, 26, { swing: dir * 34 }));
  },
  // Scratches its head, puzzled.
  scratch(st) {
    push(st, hold(['scratch0', 'scratch1'], 3, 30, { over: 'huh' }), hold(['hang'], 1, 10));
  },
};

function planMonkey(st) {
  const a = st.a;
  switch (st.want) {
    case 'startle':
      push(st, hold(['startle'], 1, STARTLE_TICKS, { over: 'bang' }));
      return;
    case 'hold':
      push(st, hold(['hold0', 'hold1'], 2, 20));
      return;
    case 'doze':
      push(st, hold(['sleep0', 'sleep1'], 10, 100, { zzz: 14 }));
      return;
    default: break;
  }
  if (st.t >= st.nextJoke) {
    st.nextJoke = Infinity;
    MONKEY_JOKES[pickJoke(st, Object.keys(MONKEY_JOKES))](st);
    push(st, ev('joke'));
    return;
  }
  // Calm: along the vine hand over hand, now and then a long jump, then hanging about.
  const to = pickSpot(st, a.u, 70);
  if (Math.abs(to - a.u) > 0.2 && chance(st, 30)) {
    const mid = a.u + (to - a.u) * 0.4;
    push(st, go(mid, 'walk', { speed: 3 }), leap(to, 24, 8, ['reach']), hold(['hang'], 1, 20, { swing: Math.sign(to - a.u) * 26 }));
  } else {
    push(st, go(to, 'walk', { speed: 3 }), hold(['hang'], 1, 16, { swing: 16 }));
  }
  const r = next(st) % 100;
  if (r < 25) push(st, hold(['scratch0', 'scratch1'], 3, 12));
  push(st, hold(['hang'], 1, rand(st, 20, 50), { swing: 5 }));
}

// ---- props --------------------------------------------------------------------------------

// What lands keeps lying this long; how far its middle sits above the ground.
const REST_TICKS = { can: 600, bone: 600, peel: 300 };
const REST_INSET = { can: 6, bone: 6, peel: 12 };
const REST_FRAME = { can: 'can2', bone: 'bone', peel: 'peel2' };

function addProp(st, p) {
  p.id = ++st.propSeq;
  p.k = 0;
  st.props.push(p);
  if (st.props.length > MAX_PROPS) {
    const i = st.props.findIndex((q) => q.rest);
    st.props.splice(i >= 0 ? i : 0, 1);
  }
  return p;
}

function headOf(st) {
  const a = st.a;
  if (st.animal === 'monkey') {
    const v = a.air ? { x: a.air.x, y: a.air.y - HANG_DROP } : vineAt(st.vine, a.u);
    return { x: v.x + a.face * 12, y: v.y + 22, ux: 0, uy: -1 };
  }
  const g = groundAt(st.W, a.p);
  const up = a.lift + (SITTING.has(a.frame) ? 64 : 46);
  const fwd = SITTING.has(a.frame) ? 6 : 26;
  const tx = -g.uy;
  const ty = g.ux;
  return { x: g.x + g.ux * up + tx * fwd * a.face, y: g.y + g.uy * up + ty * fwd * a.face, ux: g.ux, uy: g.uy };
}

function spawnZzz(st) {
  const h = headOf(st);
  addProp(st, { kind: 'zzz', x: h.x + h.ux * 14 + st.a.face * 8, y: h.y + h.uy * 14, frame: 'zzz0' });
}

// Something flies out of the bin (raccoon) or out of the monkey's hand.
function toss(st, kind) {
  const a = st.a;
  let x;
  let y;
  let vx;
  let vy;
  if (st.animal === 'monkey') {
    const v = vineAt(st.vine, a.u);
    x = v.x + a.face * 18;
    y = v.y + 30;
    vx = a.face * rand(st, 2, 4);
    vy = -rand(st, 4, 6);
  } else {
    const g = groundAt(st.W, st.bin.p);
    x = g.x + g.ux * BIN_TOP;
    y = g.y + g.uy * BIN_TOP;
    vx = (chance(st, 50) ? 1 : -1) * rand(st, 2, 4);
    vy = -rand(st, 7, 10);
  }
  const frames = kind === 'can' ? ['can0', 'can1', 'can2', 'can3'] : kind === 'peel' ? ['peel0', 'peel1', 'peel2', 'peel3'] : ['bone'];
  addProp(st, {
    kind, x, y, vx, vy, frames, frame: frames[0], angle: 0, spin: kind === 'bone' ? 30 * Math.sign(vx) : 0,
    restFrame: REST_FRAME[kind],
  });
}

function spawnButterfly(st, { p, dir }) {
  const W = st.W;
  const g = groundAt(W, p);
  const hx = g.x + g.ux * 92;
  const hy = g.y + g.uy * 92;
  const sx = W.cx + dir * W.R * 0.72;
  const sy = W.cy - W.R * 0.42;
  addProp(st, { kind: 'fly', mode: 'arrive', sx, sy, hx, hy, x: sx, y: sy, dir, frame: 'fly0' });
}

function landed(st, p) {
  const W = st.W;
  const inset = REST_INSET[p.kind];
  if (W.round) {
    if (p.y < W.cy) return false;
    const d = Math.hypot(p.x - W.cx, p.y - W.cy);
    if (d < W.ground - inset) return false;
    const k = (W.ground - inset) / d;
    p.x = W.cx + (p.x - W.cx) * k;
    p.y = W.cy + (p.y - W.cy) * k;
  } else {
    if (p.y < W.h - 6 - inset) return false;
    p.y = W.h - 6 - inset;
  }
  p.p = groundParam(W, p.x, p.y);
  return true;
}

function stepProps(st) {
  const W = st.W;
  for (const p of st.props) {
    p.k++;
    switch (p.kind) {
      case 'can': case 'bone': case 'peel':
        if (p.rest) {
          if (--p.restLeft <= 0) p.gone = true;
          break;
        }
        p.vy += 0.8;
        p.x += p.vx;
        p.y += p.vy;
        p.angle += p.spin;
        p.frame = p.frames[Math.floor(p.k / 2) % p.frames.length];
        if (p.vy > 0 && landed(st, p)) {
          p.rest = true;
          p.restLeft = REST_TICKS[p.kind];
          p.frame = p.restFrame;
          p.angle = groundAt(W, p.p).angle;
        } else if (p.x < -60 || p.x > W.w + 60 || p.y > W.h + 60) {
          p.gone = true;
        }
        break;
      case 'zzz':
        p.y -= 1.6;
        p.x += Math.sin(p.k * 0.5) * 1.2;
        p.frame = p.k < 7 ? 'zzz0' : p.k < 15 ? 'zzz1' : 'zzz2';
        if (p.k > 24) p.gone = true;
        break;
      case 'fly':
        if (p.mode === 'arrive') {
          const f = Math.min(1, p.k / 30);
          const e = f * (2 - f);
          p.x = p.sx + (p.hx - p.sx) * e + 10 * Math.sin(p.k * 0.7) * (1 - f);
          p.y = p.sy + (p.hy - p.sy) * e + 8 * Math.sin(p.k * 0.9);
          if (f >= 1) { p.mode = 'hover'; p.k = 0; }
        } else if (p.mode === 'hover') {
          p.x = p.hx + 6 * Math.sin(p.k * 0.35);
          p.y = p.hy + 5 * Math.sin(p.k * 0.5);
        } else {
          p.x += p.dir * 2.5 + 2 * Math.sin(p.k * 0.8);
          p.y -= 5.5;
          if (p.y < -40 || p.x < -40 || p.x > W.w + 40 || p.k > 90) p.gone = true;
        }
        p.frame = (p.mode === 'escape' ? p.k : Math.floor(p.k / 2)) % 2 ? 'fly1' : 'fly0';
        break;
      case 'dot':
        p.p += (p.to - p.p) * 0.6;
        if (Math.abs(p.to - p.p) < 1) p.p = p.to;
        break;
      default: break;
    }
  }
  st.props = st.props.filter((p) => !p.gone);
}

// ---- what to draw -------------------------------------------------------------------------

// The vine (monkey), drawn once with the background: filled circles { x, y, r, color }, in
// order; an empty list for the others.
export const VINE_COLORS = { dark: 0x2AC3, light: 0x4C45, leaf: 0x3BC4, leafLight: 0x5D47 };
export function critterDecor(st) {
  const out = vineDots(st.vine);
  const k = st.k;
  return k === 1 ? out : out.map((d) => ({ ...d, x: d.x * k, y: d.y * k, r: d.r * k }));
}

function vineDots(V) {
  if (!V) return [];
  const out = [];
  const len = V.x1 - V.x0;
  const n = Math.max(2, Math.ceil(len / 2));
  for (let i = 0; i <= n; i++) {
    const p = vineAt(V, i / n);
    out.push({ x: p.x, y: p.y, r: 2.6, color: VINE_COLORS.dark });
  }
  for (let i = 0; i <= n; i++) {
    const p = vineAt(V, i / n);
    out.push({ x: p.x, y: p.y - 1, r: 0.9, color: VINE_COLORS.light });
  }
  // A leaf every 34 pixels, alternately above and below.
  const leaves = Math.floor(len / 34);
  for (let i = 1; i < leaves; i++) {
    const u = i / leaves;
    const p = vineAt(V, u);
    const side = i % 2 ? 1 : -1;
    for (let k = 1; k <= 4; k++) {
      out.push({ x: p.x + side * k * 1.6, y: p.y + side * k * 2.2, r: 3.2 - Math.abs(k - 2.2) * 0.8, color: VINE_COLORS.leaf });
    }
    out.push({ x: p.x + side * 3, y: p.y + side * 4.2, r: 1, color: VINE_COLORS.leafLight });
  }
  return out;
}

function sprite(st, name, x, y, anchor, flip = false, angle = 0) {
  return {
    frame: st.index.get(name), name, x: Math.round(x * st.k), y: Math.round(y * st.k), ax: anchor[0], ay: anchor[1], flip,
    angle: Math.round(angle), scale: SCALE * st.k,
  };
}

// What to draw now, bottom first: [{ frame, name, x, y, ax, ay, flip, angle, scale }]: frame
// `frame` (`scale` times enlarged, mirrored when `flip`, turned `angle` degrees clockwise about
// its pixel (ax, ay)) with that pixel on screen point (x, y).
export function critterSprites(st) {
  const out = [];
  const a = st.a;
  const W = st.W;
  const bin = st.bin ? (() => {
    const g = groundAt(W, st.bin.p);
    return sprite(st, 'bin', g.x, g.y, ANCHOR_FEET, false, g.angle);
  })() : null;
  if (bin && !a.behind) out.push(bin);
  if (!a.hidden && a.frame !== null) {
    if (st.animal === 'monkey') {
      if (a.air) out.push(sprite(st, a.frame, a.air.x, a.air.y, ANCHOR_MID, a.face < 0));
      else {
        const v = vineAt(st.vine, a.u);
        const name = a.frame === 'hang' ? hangFrame(a.face * a.lean) : a.frame;
        out.push(sprite(st, name, v.x, v.y, ANCHOR_HAND, a.face < 0));
      }
    } else {
      const g = groundAt(W, a.p);
      out.push(sprite(st, a.frame, g.x + g.ux * a.lift, g.y + g.uy * a.lift, ANCHOR_FEET, a.face < 0, g.angle));
      if (a.carry) {
        const up = 20;
        out.push(sprite(st, a.carry, g.x + g.ux * up - g.uy * 34 * a.face, g.y + g.uy * up + g.ux * 34 * a.face, ANCHOR_MID, a.face < 0, g.angle));
      }
    }
  }
  if (bin && a.behind) out.push(bin);
  if (a.over) {
    const h = headOf(st);
    const off = st.animal === 'monkey' ? { x: a.face * 26, y: -10 } : { x: h.ux * 30, y: h.uy * 30 };
    out.push(sprite(st, a.over, h.x + off.x, h.y + off.y, ANCHOR_MID));
  }
  for (const p of st.props) {
    if (p.kind === 'dot') {
      const g = groundAt(W, p.p);
      out.push(sprite(st, 'dot', g.x + g.ux * 7, g.y + g.uy * 7, ANCHOR_MID));
    } else {
      out.push(sprite(st, p.frame, p.x, p.y, ANCHOR_MID, p.kind === 'fly' ? p.dir < 0 : false, p.angle || 0));
    }
  }
  return out;
}

// The part of the screen a sprite covers: { x, y, w, h }, whole pixels, from the tight box of
// its frame (`boxes`, or the whole frame).
export function spriteBox(s, boxes = null) {
  const [x0, y0, x1, y1] = (boxes && boxes[s.frame]) || [0, 0, SPRITE, SPRITE];
  const scale = s.scale || SCALE;
  const sx = s.flip ? -scale : scale;
  const c = Math.cos(s.angle * DEG);
  const n = Math.sin(s.angle * DEG);
  let minX = Infinity;
  let minY = Infinity;
  let maxX = -Infinity;
  let maxY = -Infinity;
  for (const bx of [x0, x1]) {
    for (const by of [y0, y1]) {
      const dx = (bx - s.ax) * sx;
      const dy = (by - s.ay) * scale;
      const x = s.x + dx * c - dy * n;
      const y = s.y + dx * n + dy * c;
      minX = Math.min(minX, x);
      maxX = Math.max(maxX, x);
      minY = Math.min(minY, y);
      maxY = Math.max(maxY, y);
    }
  }
  const x = Math.floor(minX) - 1;
  const y = Math.floor(minY) - 1;
  return { x, y, w: Math.ceil(maxX) + 1 - x, h: Math.ceil(maxY) + 1 - y };
}

const sameSprite = (a, b) => a.frame === b.frame && a.x === b.x && a.y === b.y && a.flip === b.flip && a.angle === b.angle;

// The parts of the screen to draw again between two lists of sprites (critterSprites before and
// after a step): where a sprite went away or came, merged into a few rectangles and kept on the
// screen. Sprites that stayed exactly as they were are left alone.
export function changedAreas(before, after, screen, boxes = null) {
  const W = worldOf(screen);
  const left = [...after];
  const rects = [];
  for (const s of before) {
    const i = left.findIndex((t) => sameSprite(s, t));
    if (i >= 0) left.splice(i, 1);
    else rects.push(spriteBox(s, boxes));
  }
  for (const s of after) {
    if (!before.some((t) => sameSprite(s, t))) rects.push(spriteBox(s, boxes));
  }
  return mergeRects(rects.map((r) => clipRect(r, W)).filter((r) => r.w > 0 && r.h > 0));
}

function clipRect(r, W) {
  const x = Math.max(0, r.x);
  const y = Math.max(0, r.y);
  return { x, y, w: Math.min(W.w, r.x + r.w) - x, h: Math.min(W.h, r.y + r.h) - y };
}

// Rectangles that overlap or nearly touch become one.
export function mergeRects(rects, gap = 4) {
  const out = rects.map((r) => ({ ...r }));
  for (let merged = true; merged;) {
    merged = false;
    for (let i = 0; i < out.length && !merged; i++) {
      for (let j = i + 1; j < out.length; j++) {
        const a = out[i];
        const b = out[j];
        if (a.x - gap < b.x + b.w && b.x - gap < a.x + a.w && a.y - gap < b.y + b.h && b.y - gap < a.y + a.h) {
          const x = Math.min(a.x, b.x);
          const y = Math.min(a.y, b.y);
          out[i] = { x, y, w: Math.max(a.x + a.w, b.x + b.w) - x, h: Math.max(a.y + a.h, b.y + b.h) - y };
          out.splice(j, 1);
          merged = true;
          break;
        }
      }
    }
  }
  return out;
}

// For tests and the preview: start joke `name` now (raccoon: bin, steal; cat: butterfly, laser,
// roll, sleep; monkey: banana, flip, scratch).
export function startJoke(st, name) {
  const jokes = st.animal === 'monkey' ? MONKEY_JOKES : JOKES;
  if (!jokes[name]) throw new Error(`no joke "${name}"`);
  st.queue = [];
  st.cur = null;
  st.nextJoke = Infinity;
  st.lastJoke = name;
  if (name === 'steal' && !st.props.some(stealable(st))) JOKES.bin(st, groundRange(st));
  else jokes[name](st, groundRange(st));
  push(st, ev('joke'));
}
