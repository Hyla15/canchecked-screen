// The startup screen (display.json "startup"): an animation while the dashboard starts.
// Mirrors lib/dashcore/boot_anim (StartupConfig; tested with node: test/js/boot_anim.test.mjs).

export const ANIMATIONS = ['raccoon', 'cat', 'monkey', 'off'];
export const ANIMALS = [
  { value: 'raccoon', label: 'Raccoon' }, { value: 'cat', label: 'Cat' }, { value: 'monkey', label: 'Monkey' },
];
export const ANIMATION_DEFAULT = 'raccoon';
export const SECONDS_MIN = 1;
export const SECONDS_MAX = 5;
export const SECONDS_DEFAULT = 3;

// As the firmware reads and writes it.
export function normalizeStartup(v) {
  const o = v && typeof v === 'object' ? v : {};
  const animation = ANIMATIONS.includes(o.animation) ? o.animation : ANIMATION_DEFAULT;
  const seconds = typeof o.seconds === 'number' && Number.isFinite(o.seconds)
    ? Math.round(Math.max(SECONDS_MIN, Math.min(SECONDS_MAX, o.seconds))) : SECONDS_DEFAULT;
  return { animation, seconds };
}
