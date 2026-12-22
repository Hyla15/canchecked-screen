// Colours as "#RRGGBB" text, as display.json has them.

export const HEX = /^#[0-9a-fA-F]{6}$/;

export function parseHex(c) {
  const n = parseInt(String(c).slice(1), 16);
  return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
}

export function toHex(rgb) {
  return `#${rgb.map((v) => Math.max(0, Math.min(255, Math.round(v))).toString(16).padStart(2, '0')).join('')}`.toUpperCase();
}

// `a` moved a share `t` (0..1) towards `b`.
export function mixColor(a, b, t) {
  const x = parseHex(a);
  const y = parseHex(b);
  return toHex(x.map((v, i) => v + (y[i] - v) * t));
}

// Black or white: what can be read best on `color` (screen_config.cpp textColorOn).
export function textColorOn(color) {
  const [r, g, b] = parseHex(color);
  return Math.floor((299 * r + 587 * g + 114 * b) / 1000) >= 140 ? '#000000' : '#FFFFFF';
}

// `color`, or black or white where it would be lost on `behind` (readableOn).
export function readableOn(color, behind) {
  const b = parseHex(behind);
  return parseHex(color).some((v, i) => Math.abs(v - b[i]) >= 64) ? color : textColorOn(behind);
}
