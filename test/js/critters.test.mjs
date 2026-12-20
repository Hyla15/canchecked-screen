// The animals of the page backgrounds in the browser (web/js/model/critters.js) and in the
// firmware (lib/dashcore/src/dashcore/critters.cpp) are the same: the same frames, rules and
// numbers, and the recorded walks in test/fixtures/critter_trace.json (which test/test_critters
// replays step by step on the firmware side) are what the web does today.

import assert from 'node:assert/strict';
import { test } from 'node:test';
import { readFileSync } from 'node:fs';
import { join } from 'node:path';

import {
  ANCHOR_FEET, ANCHOR_HAND, ANCHOR_MID, ANIMAL_IDS, FRAMES, HANG_STEP, SCALE, SIZE_SCALES, SPRITE,
} from '../../web/js/model/critter_frames.js';
import {
  DOZE_TICKS, FIRST_JOKE_TICKS, JOKE_TICKS, MAX_PROPS, STARTLE_TICKS, TICK_MS, carMood, changedAreas, createCritter,
  critterDecor, critterSprites, mergeRects, spriteBox, startJoke, stepCritter,
} from '../../web/js/model/critters.js';
import { decodeAnimation } from '../../web/js/model/boot_anim.js';
import { buildTrace, critterBoxes } from '../../tools/critter_trace.mjs';
import { root } from '../../tools/cli.mjs';

const cpp = readFileSync(join(root, 'lib/dashcore/src/dashcore/critters.cpp'), 'utf8');
const header = readFileSync(join(root, 'lib/dashcore/src/dashcore/critters.h'), 'utf8');
const num = (text, name) => Number(text.match(new RegExp(`${name}(?:\\[2\\])? = \\{?(\\d+)`))[1]);
const pair = (name) => cpp.match(new RegExp(`${name}\\[2\\] = \\{(\\d+), (\\d+)\\}`)).slice(1).map(Number);

test('the frames of each animal are the firmware\'s, in the same order', () => {
  const tables = { raccoon: 'kRaccoonFrames', cat: 'kCatFrames', monkey: 'kMonkeyFrames' };
  assert.deepEqual(ANIMAL_IDS, Object.keys(tables));
  for (const [animal, name] of Object.entries(tables)) {
    const body = cpp.match(new RegExp(`${name}\\[\\] = \\{([^}]*)\\}`))[1];
    assert.deepEqual(FRAMES[animal], body.match(/"(\w+)"/g).map((s) => s.slice(1, -1)), animal);
    // The sprite sheet built into the firmware has one picture per frame.
    const sheet = decodeAnimation(readFileSync(join(root, `assets/critters/${animal}.anim`)));
    assert.deepEqual([sheet.width, sheet.height, sheet.frameCount], [SPRITE, SPRITE, FRAMES[animal].length], animal);
  }
});

test('the numbers are the firmware\'s', () => {
  assert.equal(SPRITE, num(header, 'kCritterSprite'));
  assert.equal(SCALE, num(header, 'kCritterScale'));
  assert.equal(TICK_MS, num(header, 'kCritterTickMs'));
  assert.deepEqual(JOKE_TICKS, pair('kJokeTicks'));
  assert.deepEqual(FIRST_JOKE_TICKS, pair('kFirstJokeTicks'));
  assert.equal(DOZE_TICKS, num(cpp, 'kDozeTicks'));
  assert.equal(STARTLE_TICKS, num(cpp, 'kStartleTicks'));
  assert.equal(MAX_PROPS, num(cpp, 'kMaxProps'));
  assert.equal(HANG_STEP, num(cpp, 'kHangStep'));
  assert.deepEqual(ANCHOR_FEET, pair('kAnchorFeet'));
  assert.deepEqual(ANCHOR_HAND, pair('kAnchorHand'));
  assert.deepEqual(ANCHOR_MID, pair('kAnchorMid'));
});

test('the car decides the mood, with the firmware\'s limits', () => {
  assert.deepEqual(carMood({ rpm: 0 }), { engine: 'off', high: false, flash: false });
  assert.equal(carMood({}).engine, 'off', 'no RPM: the engine is off');
  assert.equal(carMood({ rpm: 800 }).engine, 'idle');
  assert.equal(carMood({ rpm: 800, speed: 20 }).engine, 'run', 'rolling is not idling');
  assert.equal(carMood({ rpm: 3000 }).engine, 'run');
  assert.ok(carMood({ rpm: 7000 }).high);
  assert.ok(carMood({ rpm: 3000, flash: true }).flash);
  assert.match(header, /float idleRpm = 1200,\s+float highRpm = 6000/);
});

test('every joke ends, and the changed areas cover what moved', () => {
  const screen = { w: 466, h: 466, round: true };
  const jokes = { raccoon: ['bin', 'steal'], cat: ['butterfly', 'laser', 'roll', 'sleep'], monkey: ['banana', 'flip', 'scratch'] };
  for (const animal of ANIMAL_IDS) {
    const boxes = critterBoxes(animal);
    for (const joke of jokes[animal]) {
      const st = createCritter({ animal, screen, occupied: [{ x: 133, y: 133, w: 200, h: 200 }], seed: 77, boxes });
      for (let i = 0; i < 30; i++) stepCritter(st);
      startJoke(st, joke);
      let ticks = 0;
      let before = critterSprites(st);
      while (st.busy && ticks < 600) {
        stepCritter(st);
        const after = critterSprites(st);
        const areas = changedAreas(before, after, screen, boxes);
        assert.ok(areas.length <= 6, `${animal} ${joke}: ${areas.length} areas`);
        for (const r of areas) assert.ok(r.w > 0 && r.h > 0 && r.x >= 0 && r.y >= 0 && r.x + r.w <= screen.w && r.y + r.h <= screen.h);
        before = after;
        ticks++;
      }
      assert.ok(ticks < 600, `${animal} ${joke} ends`);
    }
  }
});

test('an animal that was startled out of a joke has another one later', () => {
  const jokes = { raccoon: 'bin', cat: 'butterfly', monkey: 'banana' };
  const calm = carMood({ rpm: 3000, speed: 60 });
  for (const animal of ANIMAL_IDS) {
    const st = createCritter({ animal, screen: { w: 466, h: 466, round: true }, occupied: [], seed: 5, boxes: critterBoxes(animal) });
    startJoke(st, jokes[animal]);
    for (let i = 0; i < 8; i++) stepCritter(st, calm);
    assert.equal(st.nextJoke, Infinity, `${animal} is in a joke`);
    // Not at once: a jump is finished first.
    for (let i = 0; i < 60 && st.want !== 'startle'; i++) stepCritter(st, carMood({ rpm: 7200, flash: true }));
    assert.equal(st.want, 'startle', animal);
    assert.ok(st.nextJoke >= st.t + JOKE_TICKS[0] && st.nextJoke <= st.t + JOKE_TICKS[1], `${animal}: the next one at ${st.nextJoke}`);
    let again = false;
    for (let i = 0; i < JOKE_TICKS[1] + 200 && !again; i++) {
      stepCritter(st, calm);
      again = st.nextJoke === Infinity;
    }
    assert.ok(again, `${animal} jokes again`);
  }
});

test('every size is drawn that much bigger and keeps to the screen', () => {
  const jokes = { raccoon: ['bin', 'steal'], cat: ['butterfly', 'laser', 'roll', 'sleep'], monkey: ['banana', 'flip', 'scratch'] };
  const item = { x: 148, y: 148, w: 170, h: 170 };
  for (const screen of [{ w: 466, h: 466, round: true }, { w: 480, h: 320, round: false }]) {
    for (const animal of ANIMAL_IDS) {
      const boxes = critterBoxes(animal);
      const heights = [];
      for (let size = 1; size <= SIZE_SCALES.length; size++) {
        const st = createCritter({ animal, screen, occupied: [item], seed: 1000 + size, boxes, size });
        const first = critterSprites(st);
        heights.push(spriteBox(first[first.length - 1], boxes).h);
        for (const d of critterDecor(st)) assert.ok(d.x > -5 && d.x < screen.w + 5 && d.y > 0 && d.y < screen.h, `${animal} ${size}: the vine`);
        let t = 0;
        for (const joke of jokes[animal]) {
          startJoke(st, joke);
          for (let i = 0; i < 260; i++, t++) {
            stepCritter(st, t % 400 < 300 ? null : carMood({ rpm: 900, speed: 0 }));
            for (const s of critterSprites(st)) {
              assert.equal(s.scale, SIZE_SCALES[size - 1]);
              // The animal's feet or hand (and the bin) stay on the screen; a butterfly or a
              // thrown can may fly off.
              const own = (s.ax === ANCHOR_FEET[0] && s.ay === ANCHOR_FEET[1]) || (s.ax === ANCHOR_HAND[0] && s.ay === ANCHOR_HAND[1]);
              if (own) assert.ok(s.x >= 0 && s.x <= screen.w && s.y >= 0 && s.y <= screen.h + 4, `${animal} size ${size} ${joke}: ${s.name} at ${s.x},${s.y}`);
            }
          }
        }
      }
      // Each size step makes the animal bigger.
      for (let i = 1; i < heights.length; i++) assert.ok(heights[i] > heights[i - 1], `${animal}: ${heights.join(' < ')}`);
    }
  }
});

test('nearby rectangles merge into one', () => {
  assert.deepEqual(mergeRects([{ x: 0, y: 0, w: 10, h: 10 }, { x: 12, y: 0, w: 10, h: 10 }]), [{ x: 0, y: 0, w: 22, h: 10 }]);
  assert.equal(mergeRects([{ x: 0, y: 0, w: 10, h: 10 }, { x: 100, y: 100, w: 10, h: 10 }]).length, 2);
});

test('the recorded walks for the firmware test are up to date (node tools/critter_trace.mjs)', () => {
  const stored = JSON.parse(readFileSync(join(root, 'test/fixtures/critter_trace.json'), 'utf8'));
  assert.deepEqual(stored, JSON.parse(JSON.stringify(buildTrace())));
});
