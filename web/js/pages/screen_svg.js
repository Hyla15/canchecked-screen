// What the SVG previews of the dashboard's screen share: its outline (a circle on a round screen,
// otherwise a rectangle with rounded corners), the shift lights and the text of a number.

import { labelWithPeak } from '../model/screen.js';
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

// The path of a piece of a ring; its angles are in degrees, clockwise from the top.
function arcPath({ cx, cy, inner, outer, from, to }) {
  const at = (r, degrees) => {
    const a = (degrees * Math.PI) / 180;
    return `${(cx + r * Math.sin(a)).toFixed(1)} ${(cy - r * Math.cos(a)).toFixed(1)}`;
  };
  return `M${at(outer, from)}A${outer} ${outer} 0 0 1 ${at(outer, to)}L${at(inner, to)}A${inner} ${inner} 0 0 0 ${at(inner, from)}Z`;
}

// The shift lights, all of them on: `lamps` from shiftLamps (model/shift_light.js).
export function lampsSvg(lamps) {
  return lamps.map((l) => {
    if (l.kind === 'disc') return svg('circle', { class: 'shift-dot', cx: l.x, cy: l.y, r: l.r, fill: l.color });
    // Each piece of the solid band has an edge in its own colour: no lines between them.
    const paint = { class: 'shift-band', fill: l.color, stroke: l.color };
    return l.kind === 'arc' ? svg('path', { ...paint, d: arcPath(l) })
      : svg('rect', { ...paint, x: l.x, y: l.y, width: l.w, height: l.h });
  });
}

// The label and the unit of a number in rect `r`, `size` pixels high around `cy`. The label goes
// where `align` says, the unit stays under the number: in the middle.
export function numberSvg(r, cy, size, { label, peak, unit }, align) {
  const middle = r.x + r.w / 2;
  const side = r.w * 0.06;
  const at = {
    left: { x: r.x + side, anchor: 'start' }, center: { x: middle, anchor: 'middle' }, right: { x: r.x + r.w - side, anchor: 'end' },
  }[align];
  return [
    svg('text', { x: at.x, y: cy - (unit ? size * 0.35 : 0), style: `font-size:${size}px;text-anchor:${at.anchor}` }, labelWithPeak({ label, peak })),
    unit ? svg('text', { class: 'unit', x: middle, y: cy + size * 0.75, style: `font-size:${size * 0.75}px` }, unit) : null,
  ];
}
