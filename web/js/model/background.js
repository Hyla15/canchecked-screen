// A page's background (display.json page "background"): the theme's background colour (the
// default), a picture or a GIF (a file uploaded with PUT /api/background/<id>), with or without
// an animal walking over it (model/critters.js). Stored only when it differs from the default;
// firmware that does not know it skips it. Tested with node: test/js/background.test.mjs.

import { ANIMAL_IDS, DEFAULT_SIZE, SIZE_SCALES } from './critter_frames.js';
import { ANIMALS as STARTUP_ANIMALS } from './startup.js';

export const BACKGROUND_TYPES = [
  { value: 'theme', label: 'Colour' },
  { value: 'picture', label: 'Picture' },
  { value: 'gif', label: 'GIF' },
];
export const ANIMAL_SIZES = ['Tiny', 'Small', 'Medium', 'Large', 'Huge'];  // animalSize 1 .. 5
export const ANIMALS = [{ value: '', label: 'None' }, ...STARTUP_ANIMALS];  // the animals of the startup screen
export const MAX_DARKEN = 90;        // percent
// The places for pictures and GIFs on the dashboard, "1" .. "32" (dash::kBackgroundFiles): the room
// on the dashboard is what limits them.
export const BACKGROUND_FILES = Array.from({ length: 32 }, (_, i) => String(i + 1));
export const DEFAULT_COLOR = '#000000';

const HEX = /^#[0-9A-Fa-f]{6}$/;

// Every field filled in: { type, file, darken, animal, animalSize }.
export function normalizeBackground(b) {
  const src = b && typeof b === 'object' ? b : {};
  const type = BACKGROUND_TYPES.some((t) => t.value === src.type) ? src.type : 'theme';
  const file = BACKGROUND_FILES.includes(String(src.file)) ? String(src.file) : '';
  const darken = Number.isFinite(src.darken) ? Math.max(0, Math.min(MAX_DARKEN, Math.round(src.darken))) : 0;
  const animal = ANIMAL_IDS.includes(src.animal) ? src.animal : '';
  const animalSize = Number.isFinite(src.animalSize)
    ? Math.max(1, Math.min(SIZE_SCALES.length, Math.round(src.animalSize))) : DEFAULT_SIZE;
  return { type, file, darken, animal, animalSize };
}

// What display.json keeps: only what differs from the default; undefined for the default.
export function storedBackground(b) {
  const n = normalizeBackground(b);
  const out = {};
  if (n.type !== 'theme') {  // a picture or GIF
    out.type = n.type;
    if (n.file) out.file = n.file;
    if (n.darken) out.darken = n.darken;
  }
  if (n.animal) out.animal = n.animal;
  if (n.animal && n.animalSize !== DEFAULT_SIZE) out.animalSize = n.animalSize;
  return Object.keys(out).length ? out : undefined;
}

// The colour under everything: the theme's background colour.
export function baseColor(theme) {
  const t = theme && typeof theme.background === 'string' && HEX.test(theme.background) ? theme.background : DEFAULT_COLOR;
  return t.toUpperCase();
}

// A picture or GIF file is shown (when one is chosen).
export function usesFile(b) {
  const n = normalizeBackground(b);
  return n.type !== 'theme' && !!n.file;
}
