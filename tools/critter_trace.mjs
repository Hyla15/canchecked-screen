// A recorded run of the animals (web/js/model/critters.js), so the firmware's port
// (lib/dashcore critters.cpp) can prove it does exactly the same: test/test_critters replays
// the same runs and compares every step. test/js/critters.test.mjs checks that this file still
// matches the web's rules.
//
//   node tools/critter_trace.mjs    writes test/fixtures/critter_trace.json
//
// Each case: an animal on a screen with some items, a seed, what the car does (from tick on:
// rpm, speed, shift light), jokes started at given ticks, and per step a checksum of what is
// drawn and of the changed areas ("frame,x,y,flip,angle;...|x,y,w,h;...", FNV-1a, 8 hex
// digits per step), with the whole text every 100 steps (to find where a difference starts).

import { readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { decodeAnimation } from '../web/js/model/boot_anim.js';
import { spriteBox } from '../web/js/model/critter_frames.js';
import {
  carMood, changedAreas, createCritter, critterDecor, critterSprites, startJoke, stepCritter,
} from '../web/js/model/critters.js';
import { isMain, root } from './cli.mjs';

// The tight box of every frame of an animal's sprite file.
export function critterBoxes(animal) {
  const anim = decodeAnimation(new Uint8Array(readFileSync(join(root, 'assets/critters', `${animal}.anim`))));
  return Array.from({ length: anim.frameCount }, (_, i) => spriteBox(anim.frame(i)));
}

const ITEMS = [
  { x: 148, y: 30, w: 170, h: 170 }, { x: 30, y: 204, w: 120, h: 120 }, { x: 316, y: 204, w: 120, h: 120 },
];

// What the car does from tick `at` on.
const CALM = [];
const DRIVE = [
  { at: 0, rpm: 900, speed: 0, flash: false },      // idling: dozes off
  { at: 120, rpm: 3000, speed: 50, flash: false },  // driving: wakes up
  { at: 200, rpm: 6800, speed: 120, flash: false }, // high revs
  { at: 260, rpm: 7200, speed: 130, flash: true },  // shift light
  { at: 275, rpm: 7200, speed: 130, flash: false },
  { at: 300, rpm: 3000, speed: 60, flash: false },
  { at: 420, rpm: 0, speed: null, flash: false },   // engine off
];

// The shift light flashes during a joke, and then nothing more happens.
const BROKEN_OFF = [
  { at: 0, rpm: 3000, speed: 60, flash: false }, { at: 15, rpm: 7200, speed: 60, flash: true }, { at: 25, rpm: 3000, speed: 60, flash: false },
];

// The joke at tick 5 and every `step` ticks after it (refused while the animal is busy).
const everyTicks = (step, until, joke) =>
  Array.from({ length: Math.ceil((until - 5) / step) }, (_, i) => [5 + i * step, joke]);

export const CASES = [
  { animal: 'raccoon', screen: { w: 466, h: 466, round: true }, occupied: ITEMS, seed: 12345, ticks: 900, car: CALM, jokes: [[5, 'bin'], [300, 'steal'], [600, 'bin']] },
  { animal: 'raccoon', screen: { w: 466, h: 466, round: true }, occupied: [], seed: 7, ticks: 700, car: DRIVE, jokes: [] },
  { animal: 'cat', screen: { w: 466, h: 466, round: true }, occupied: ITEMS, seed: 99, ticks: 900, car: CALM, jokes: [[5, 'butterfly'], [200, 'laser'], [400, 'roll'], [520, 'sleep']] },
  { animal: 'cat', screen: { w: 480, h: 320, round: false }, occupied: [{ x: 10, y: 10, w: 200, h: 150 }], seed: 4242, ticks: 700, car: DRIVE, jokes: [] },
  { animal: 'monkey', screen: { w: 466, h: 466, round: true }, occupied: ITEMS, seed: 2024, ticks: 900, car: CALM, jokes: [[5, 'banana'], [200, 'flip'], [400, 'scratch']] },
  { animal: 'monkey', screen: { w: 466, h: 466, round: true }, occupied: [], seed: 31337, ticks: 700, car: DRIVE, jokes: [] },
  // The other sizes (animalSize 1 .. 5; 3 is the default above).
  { animal: 'raccoon', size: 1, screen: { w: 466, h: 466, round: true }, occupied: ITEMS, seed: 555, ticks: 700, car: DRIVE, jokes: [[5, 'bin'], [300, 'steal']] },
  { animal: 'cat', size: 2, screen: { w: 466, h: 466, round: true }, occupied: ITEMS, seed: 808, ticks: 600, car: CALM, jokes: [[5, 'laser'], [300, 'butterfly']] },
  { animal: 'cat', size: 5, screen: { w: 480, h: 320, round: false }, occupied: [], seed: 909, ticks: 600, car: DRIVE, jokes: [[5, 'roll']] },
  { animal: 'monkey', size: 4, screen: { w: 466, h: 466, round: true }, occupied: ITEMS, seed: 77, ticks: 600, car: CALM, jokes: [[5, 'flip'], [200, 'banana']] },
  { animal: 'raccoon', size: 5, screen: { w: 466, h: 466, round: true }, occupied: [], seed: 4711, ticks: 600, car: CALM, jokes: [[5, 'bin']] },
  // A rectangular screen, where things land on a flat floor; the raccoon empties the bin so often
  // that the oldest rubbish has to go (MAX_PROPS).
  { animal: 'raccoon', screen: { w: 480, h: 320, round: false }, occupied: [], seed: 64, ticks: 700, car: CALM, jokes: everyTicks(60, 700, 'bin') },
  { animal: 'monkey', screen: { w: 480, h: 320, round: false }, occupied: [], seed: 65, ticks: 600, car: DRIVE, jokes: everyTicks(60, 600, 'banana') },
  // Long enough for the next joke after one that was broken off.
  { animal: 'cat', screen: { w: 466, h: 466, round: true }, occupied: ITEMS, seed: 1701, ticks: 900, car: BROKEN_OFF, jokes: [[5, 'butterfly']] },
  { animal: 'monkey', screen: { w: 466, h: 466, round: true }, occupied: ITEMS, seed: 1702, ticks: 900, car: BROKEN_OFF, jokes: [[5, 'banana']] },
];

export function carAt(car, tick) {
  let seg = null;
  for (const s of car) if (s.at <= tick) seg = s;
  return seg;
}

// FNV-1a of a text (the firmware test builds the same text).
export function fnv(text) {
  let h = 0x811c9dc5;
  for (let i = 0; i < text.length; i++) {
    h ^= text.charCodeAt(i);
    h = Math.imul(h, 0x01000193) >>> 0;
  }
  return h;
}

export const spriteText = (list) => list.map((s) => `${s.frame},${s.x},${s.y},${s.flip ? 1 : 0},${s.angle};`).join('');
export const rectText = (list) => list.map((r) => `${r.x},${r.y},${r.w},${r.h};`).join('');

export function runCase(c) {
  const boxes = critterBoxes(c.animal);
  const st = createCritter({ animal: c.animal, screen: c.screen, occupied: c.occupied, seed: c.seed, boxes, size: c.size });
  const decor = critterDecor(st);
  const steps = [];
  const snapshots = [];
  let before = critterSprites(st);
  for (let t = 0; t < c.ticks; t++) {
    for (const [at, name] of c.jokes) if (at === t) startJoke(st, name);
    const seg = carAt(c.car, t);
    const mood = seg ? carMood({ rpm: seg.rpm, speed: seg.speed, flash: seg.flash }) : null;
    stepCritter(st, mood);
    const after = critterSprites(st);
    const areas = changedAreas(before, after, c.screen, boxes);
    const text = `${spriteText(after)}|${rectText(areas)}`;
    steps.push(fnv(text).toString(16).padStart(8, '0'));
    if (t % 100 === 0) snapshots.push([t, text]);
    before = after;
  }
  return {
    // Every 25th circle of the vine (the firmware keeps them as floats: compared within 0.01).
    decor: decor.filter((d, i) => i % 25 === 0).map((d) => [+d.x.toFixed(3), +d.y.toFixed(3), +d.r.toFixed(3), d.color]),
    decorCount: decor.length,
    steps: steps.join(''),
    snapshots,
  };
}

export function buildTrace() {
  return {
    about: 'Recorded by tools/critter_trace.mjs from web/js/model/critters.js; test/test_critters replays it.',
    cases: CASES.map((c) => ({ ...c, ...runCase(c) })),
  };
}

if (isMain(import.meta.url)) {
  const out = join(root, 'test/fixtures/critter_trace.json');
  writeFileSync(out, `${JSON.stringify(buildTrace())}\n`);
  console.log(`wrote ${out}`);
}
