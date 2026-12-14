// The outline of the dashboard's screen in the SVG previews: a circle on a round screen,
// otherwise a rectangle with rounded corners.

import { svg } from '../ui.js';

export function screenShape(w, hgt, round) {
  return round
    ? svg('circle', { class: 'screen', cx: w / 2, cy: hgt / 2, r: Math.min(w, hgt) / 2 - 2 })
    : svg('rect', { class: 'screen', x: 2, y: 2, width: w - 4, height: hgt - 4, rx: 12 });
}

// A preview of screen `sc` ({ w, h, round }) in screen pixels: its outline with `kids` on top.
// With `label` it is an image of that name for screen readers, without one it is decoration.
export function screenPreview(sc, kids = [], label = null) {
  const role = label ? { role: 'img', 'aria-label': label } : { 'aria-hidden': 'true' };
  return svg('svg', { class: 'preview', viewBox: `0 0 ${sc.w} ${sc.h}`, ...role },
    screenShape(sc.w, sc.h, sc.round), kids);
}
