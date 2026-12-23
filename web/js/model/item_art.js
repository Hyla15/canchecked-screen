// Texts, icons and pictures on a page of your own (item types "text", "icon" and "picture"): their
// settings, and how they fit in their place, as the firmware does it (dashcore/item_art.h). Tested with
// node: test/js/item_art.test.mjs.

import { BACKGROUND_FILES, normalizeBackground, usesFile } from './background.js';
import { ICON_NAMES } from './item_icons.js';
import { normalizeAlign } from './label_align.js';

export const ART_TYPES = ['text', 'icon', 'picture'];
export const ART_COLOR = '#FFFFFF';
export const MAX_TEXT_BYTES = 48;
export const TEXT_SIZE = 0.82;       // of the height of its place, to the em
export const TEXT_BASELINE = 0.365;  // of its size below the middle: capitals are in the middle

const HEX = /^#[0-9a-f]{6}$/i;

// The screen's fonts have the printable ASCII characters; it draws a degree sign itself.
const canShow = (ch) => /^[ -~°]$/u.test(ch);

export const shownText = (text) => [...String(text)].filter(canShow).join('');
// What the screen leaves out of a text, each once.
export const missingChars = (text) => [...new Set([...String(text)].filter((ch) => !canShow(ch)))];

// Phones type curly quotes, long dashes and one character for three dots by themselves: the plain ones,
// which the screen has.
const PLAIN = { '‘': "'", '’': "'", '“': '"', '”': '"', '–': '-', '—': '-', '…': '...', '\u00a0': ' ', 'º': '°' };
export const plainText = (text) => String(text).replace(/[‘’“”–—…\u00a0º]/g, (ch) => PLAIN[ch]);

// At most MAX_TEXT_BYTES as UTF-8, whole characters.
export function cutText(text) {
  const encoder = new TextEncoder();
  let out = '';
  let bytes = 0;
  for (const ch of String(text)) {
    bytes += encoder.encode(ch).length;
    if (bytes > MAX_TEXT_BYTES) break;
    out += ch;
  }
  return out;
}

// The settings of a text, icon or picture as the firmware stores them.
export function artOptions(it) {
  const opacity = Number.isFinite(it.opacity) ? Math.max(0, Math.min(100, Math.round(it.opacity))) : 100;
  const color = HEX.test(it.color) ? it.color.toUpperCase() : (it.type === 'picture' ? null : ART_COLOR);
  const align = normalizeAlign(it.align);
  return {
    ...(it.type === 'text' ? { text: cutText(it.text ?? ''), ...(align === 'center' ? {} : { align }) } : {}),
    ...(it.type === 'icon' ? { icon: ICON_NAMES.includes(it.icon) ? it.icon : 'warning' } : {}),
    ...(it.type === 'picture' ? { file: BACKGROUND_FILES.includes(String(it.file)) ? String(it.file) : '0' } : {}),
    ...(color ? { color } : {}),
    ...(opacity === 100 ? {} : { opacity }),
  };
}

// Whether there is something to show: a text without characters or a picture without a file is no item.
export const hasArt = (it) => (it.type === 'text' ? it.text !== '' : it.type !== 'picture' || it.file !== '0');

// The largest place for a picture of w x h in the middle of `area`, with its own shape.
export function fitInside(area, w, h) {
  const wide = w * area.h > h * area.w;
  const fw = wide ? area.w : Math.max(1, Math.floor((w * area.h + Math.floor(h / 2)) / h));
  const fh = wide ? Math.max(1, Math.floor((h * area.w + Math.floor(w / 2)) / w)) : area.h;
  return { x: area.x + Math.floor((area.w - fw) / 2), y: area.y + Math.floor((area.h - fh) / 2), w: fw, h: fh };
}

// The uploaded pictures and GIFs that a page needs: that of its background, and those on it as items, also
// while it has another layout: it can go back to its own.
export function filesOf(page) {
  const b = normalizeBackground(page && page.background);
  const items = page?.custom?.items;  // of a backup, that can be anything
  const pictures = Array.isArray(items) ? items.filter((it) => it?.type === 'picture' && ['string', 'number'].includes(typeof it.file)) : [];
  return [...new Set([...(usesFile(b) ? [b.file] : []), ...pictures.map((it) => String(it.file))])];
}

// Takes the items that show file `id` off the pages of `cfg`. Returns the numbers of those pages.
export function dropPicture(cfg, id) {
  return ((cfg && cfg.pages) || []).flatMap((p, i) => {
    const items = p.custom && p.custom.items;
    if (!items || !items.some((it) => it.type === 'picture' && String(it.file) === id)) return [];
    p.custom.items = items.filter((it) => it.type !== 'picture' || String(it.file) !== id);
    return [i];
  });
}
