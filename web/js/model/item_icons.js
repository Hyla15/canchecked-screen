// The icons for a page of your own (item type "icon"), drawn with lines, areas and dots on a square of 64 x 64.
// The previews show them as they are here (pages/item_art.js); the screen has them as pictures, made from
// this file by tools/make_icons.mjs (assets/icons/icons.anim). In the order of dash::ItemIcon.
//
//   { line: [[x, y], ...], w, close }  a line w wide with round ends and corners
//   { fill: [[x, y], ...] }            an area
//   { dot: [x, y, r] }                 a disc

export const ICON_SIDE = 64;

// Points of an arc around (x, y), clockwise from `a0` to `a1` degrees (0 is to the right).
function arc(x, y, r, a0, a1, steps = 24) {
  return Array.from({ length: steps + 1 }, (_, i) => {
    const a = ((a0 + ((a1 - a0) * i) / steps) * Math.PI) / 180;
    return [Number((x + r * Math.cos(a)).toFixed(2)), Number((y + r * Math.sin(a)).toFixed(2))];
  });
}

const box = (x0, y0, x1, y1) => [[x0, y0], [x1, y0], [x1, y1], [x0, y1]];

// A drop with its point at (x, top): the disc below it, and the two lines that touch that.
function drop(x, top, y, r) {
  const a = (Math.asin(r / (y - top)) * 180) / Math.PI;
  return { fill: [[x, top], ...arc(x, y, r, -a, 180 + a)] };
}

export const ICONS = {
  oil: {
    label: 'Oil',
    shapes: [
      { fill: [[15, 29], [40, 29], [57, 20], [61, 25], [44, 47], [15, 47]] },
      { line: [[15, 33], [6, 29], [4, 35], [15, 42]], w: 4 },
      { line: [[27, 29], [27, 22]], w: 5 },
      { line: [[20, 20], [34, 20]], w: 4 },
      drop(58, 32, 42, 4),
    ],
  },
  water: { label: 'Water', shapes: [drop(32, 5, 40, 18)] },
  battery: {
    label: 'Battery',
    shapes: [
      { line: box(7, 19, 57, 51), w: 5, close: true },
      { fill: box(13, 10, 23, 18) },
      { fill: box(41, 10, 51, 18) },
      { line: [[14, 35], [25, 35]], w: 4 },
      { line: [[39, 35], [50, 35]], w: 4 },
      { line: [[44.5, 29.5], [44.5, 40.5]], w: 4 },
    ],
  },
  fuel: {
    label: 'Fuel',
    shapes: [
      { line: [[12, 56], [12, 10], [37, 10], [37, 56]], w: 5 },
      { line: [[7, 57], [42, 57]], w: 5 },
      { fill: box(17, 16, 32, 29) },
      { line: [[37, 34], [45, 34], [45, 48], [47, 51], [51, 51], [54, 48], [54, 24], [45, 14]], w: 4 },
    ],
  },
  turbo: {
    label: 'Turbo',
    shapes: [
      { line: [[57, 12], [26, 12], ...arc(26, 36, 20, -110, -350), [46, 31], [57, 31]], w: 5 },
      { line: [[58, 8], [58, 35]], w: 5 },
      { dot: [26, 36, 4.5] },
      ...[0, 60, 120, 180, 240, 300].map((a) => ({ line: arc(26, 36, 9, a, a, 1).slice(1).concat(arc(26, 36, 13.5, a + 28, a + 28, 1).slice(1)), w: 3.6 })),
    ],
  },
  temperature: {
    label: 'Temperature',
    shapes: [
      { line: [...arc(26, 46, 12, -54.3, 234.3), [19, 13], ...arc(26, 13, 7, 180, 360)], w: 4, close: true },
      { dot: [26, 46, 7] },
      { line: [[26, 46], [26, 22]], w: 5 },
      { line: [[43, 14], [53, 14]], w: 4 },
      { line: [[43, 24], [50, 24]], w: 4 },
      { line: [[43, 34], [53, 34]], w: 4 },
    ],
  },
  warning: {
    label: 'Warning',
    shapes: [
      { line: [[32, 9], [59, 55], [5, 55]], w: 6, close: true },
      { line: [[32, 25], [32, 39]], w: 5.5 },
      { dot: [32, 47.5, 3.2] },
    ],
  },
};
export const ICON_NAMES = Object.keys(ICONS);
