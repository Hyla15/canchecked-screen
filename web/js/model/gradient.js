// A colour that goes along with a value (display.json values[].gradient), the same as
// lib/dashcore/src/dashcore/gradient.cpp: { on: 'both', 'number' or 'meter', points: [{ at, color }] },
// two to four points in the channel's own unit, with tints between them. Pure functions; the editor is
// pages/gradient_editor.js. Examples for both sides: test/fixtures/gradients.json.

import { HEX, mixColor } from './color.js';

export const GRADIENT_ON = [{ value: 'both', label: 'Both' }, { value: 'number', label: 'Number' }, { value: 'meter', label: 'Meter' }];
export const MIN_POINTS = 2;
export const MAX_POINTS = 4;
export const GRADIENT_STEPS = 16;  // tints from one point to the next

// As the firmware keeps it, or null when it is no gradient.
export function normalizeGradient(g) {
  const points = (Array.isArray(g?.points) ? g.points : [])
    .filter((p) => Number.isFinite(p?.at) && Math.abs(p.at) <= 1e9 && HEX.test(p.color || '')).slice(0, MAX_POINTS)
    .map((p) => ({ at: p.at, color: p.color.toUpperCase() })).sort((a, b) => a.at - b.at)
    .filter((p, i, all) => i === 0 || p.at !== all[i - 1].at);
  if (points.length < MIN_POINTS) return null;
  return { ...(g.on === 'number' || g.on === 'meter' ? { on: g.on } : {}), points };
}

// The colour at `value`, in the channel's own unit; null without a gradient.
export function gradientColor(g, value) {
  const n = normalizeGradient(g);
  if (!n || !Number.isFinite(value)) return null;
  const { points } = n;
  if (value <= points[0].at) return points[0].color;
  for (let i = 1; i < points.length; i++) {
    const a = points[i - 1];
    const b = points[i];
    if (value >= b.at) continue;
    const t = (value - a.at) / (b.at - a.at);
    return mixColor(a.color, b.color, Math.floor(t * GRADIENT_STEPS + 0.5) / GRADIENT_STEPS);
  }
  return points[points.length - 1].color;
}

// The colours it gives the number and the meter at `value`: "#RRGGBB" or null.
export function gradientTints(g, value) {
  const color = gradientColor(g, value);
  return { number: g?.on === 'meter' ? null : color, meter: g?.on === 'number' ? null : color };
}

// A gradient to begin with, over the scale { min, max } of a value: blue when it is low, white, red.
export function newGradient({ min, max }) {
  const at = (f) => Number((min + (max - min) * f).toPrecision(2));
  return { points: [{ at: at(0.25), color: '#378ADD' }, { at: at(0.6), color: '#FFFFFF' }, { at: at(0.9), color: '#E24B4A' }] };
}

// One more point: halfway the largest gap, in the colour that it has there.
export function withPoint(g) {
  const n = normalizeGradient(g);
  if (!n || n.points.length >= MAX_POINTS) return n;
  const gaps = n.points.slice(1).map((p, i) => p.at - n.points[i].at);
  const i = gaps.indexOf(Math.max(...gaps));
  const at = Number((n.points[i].at + gaps[i] / 2).toPrecision(6));
  const points = [...n.points];
  points.splice(i + 1, 0, { at, color: gradientColor(n, at) });
  return { ...n, points };
}
