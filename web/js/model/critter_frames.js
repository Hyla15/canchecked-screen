// The frames of the animals that walk over a page's background (display.json page
// "background": raccoon, cat or monkey), in the order of their sprite files. One file per animal
// (assets/critters/<animal>.anim, format DBA1 of model/boot_anim.js, made by
// tools/make_critters.mjs): square frames of SPRITE pixels, shown SCALE times enlarged, with the
// colour 0 (black) see-through. The firmware has the same lists (lib/dashcore critters.cpp);
// test/js/critters.test.mjs compares them.
//
// Where a frame sits: an animal standing, sitting or lying has its feet at ANCHOR_FEET (the
// middle of the ground line); the monkey hanging from its vine has its hand at ANCHOR_HAND; a
// curled-up somersault and the props have their middle at ANCHOR_MID.

export const SPRITE = 48;

// The tight box [x0, y0, x1, y1] (x1, y1 past the last pixel) of a frame's drawn pixels (not 0);
// all zero for an empty frame. The firmware takes the same boxes (display/backdrop.cpp).
export function spriteBox(px) {
  let x0 = SPRITE;
  let y0 = SPRITE;
  let x1 = 0;
  let y1 = 0;
  for (let y = 0; y < SPRITE; y++) {
    for (let x = 0; x < SPRITE; x++) {
      if (!px[y * SPRITE + x]) continue;
      x0 = Math.min(x0, x);
      y0 = Math.min(y0, y);
      x1 = Math.max(x1, x + 1);
      y1 = Math.max(y1, y + 1);
    }
  }
  return x1 > x0 ? [x0, y0, x1, y1] : [0, 0, 0, 0];
}
export const SCALE = 2;
// The sizes of an animal (background "animalSize" 1 to 5): its sprites this many times
// enlarged; the default (3) is SCALE. As the firmware (critters.cpp critterScale).
export const SIZE_SCALES = [1, 1.5, 2, 2.5, 3];
export const DEFAULT_SIZE = 3;
export const sizeScale = (size) => SIZE_SCALES[(Number.isInteger(size) && size >= 1 && size <= SIZE_SCALES.length ? size : DEFAULT_SIZE) - 1];
export const ANCHOR_FEET = [24, 45];
export const ANCHOR_HAND = [24, 3];
export const ANCHOR_MID = [24, 24];

const seq = (name, n) => Array.from({ length: n }, (_, i) => `${name}${i}`);

const PROPS = ['zzz0', 'zzz1', 'zzz2', 'bang'];

export const FRAMES = {
  raccoon: [
    ...seq('walk', 6), ...seq('sneak', 6), ...seq('run', 4), 'sit', 'look0', 'look1', 'sleep0', 'sleep1', 'startle',
    'hold0', 'hold1', 'dive0', 'dive1', 'peek0', 'peek1',
    'bin', ...seq('can', 4), 'bone', ...PROPS,
  ],
  cat: [
    ...seq('walk', 6), ...seq('run', 4), 'sit', 'look0', 'look1', 'sleep0', 'sleep1', 'startle', 'hold0', 'hold1',
    'crouch0', 'crouch1', 'leap', 'land', ...seq('roll', 4), 'wash0', 'wash1',
    'fly0', 'fly1', 'dot', ...PROPS,
  ],
  monkey: [
    ...seq('hang', 9), 'eat0', 'eat1', 'toss', ...seq('flip', 8), 'scratch0', 'scratch1', 'sleep0', 'sleep1', 'startle',
    'hold0', 'hold1', 'reach',
    'banana', ...seq('peel', 4), 'huh', ...PROPS,
  ],
};

export const ANIMAL_IDS = Object.keys(FRAMES);

// Index of frame `name` of `animal`, or -1.
export function frameIndex(animal, name) {
  return (FRAMES[animal] || []).indexOf(name);
}

// The monkey's hanging frames lean from -40° to 40° in steps of 10°.
export const HANG_STEP = 10;
export const hangFrame = (deg) => `hang${Math.max(0, Math.min(8, Math.round(deg / HANG_STEP) + 4))}`;
