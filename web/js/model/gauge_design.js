// The gauge designs: their look (colours and options), as display.json stores it, and the shapes
// each one draws. The same rules as lib/dashcore/src/dashcore/gauge_design.cpp, so the preview
// draws what the screen draws (test/js/gauge.test.mjs compares the defaults).
// pages/gauge_svg.js turns the shapes into SVG. The designs on a round plate are in
// gauge_plate.js.
//
// A look: { design, arc, scaleNumbers, minorTicks, needle, band, colors: { role: "#RRGGBB" },
// opacity: { face: 60 } }. `opacity`: how much of what lies behind the dial and the empty part of a
// band these hide, in percent.
// Only what differs from the design's defaults is stored; a missing look is Classic with its
// defaults, which is the gauge as it was before there were designs.
//
// Shapes (coordinates relative to the widget's top-left corner, angles in degrees, 0 to the
// right, clockwise):
//   { k: 'arc', r0, r1, a0, a1, color, caps }   band from radius r0 (outer) to r1 around the
//                                                 centre; caps: [start, end] round ends
//   { k: 'disc', x, y, r, color }
//   { k: 'line', x0, y0, x1, y1, t0, t1, color } wedge, t0/t1 half its width at each end
//   { k: 'rect', x, y, w, h, color }
//   { k: 'num', a, rIn, size, text, color, font } scale number: centred at angle a, its
//                                                 middle `rIn - 0.85 x font height` from the centre
//   { k: 'text', x, y, size, text, color, font }  centred at (x, y)
// `veil`: 'face' or 'track' for what can let the background through (`opacity`).

import {
  ARC_IDS, DESIGN_IDS, designOf, designValues, gaugeAngle, gaugeFraction, gaugeMaxIntervals, gaugePoint, gaugeTickLabels,
  gaugeTickText, gaugeTicks, hasPlate,
} from './gauge.js';
import { HEX, mixColor } from './color.js';
import { plateDial, plateValue } from './gauge_plate.js';
import { zoneAt, zonePieces } from './plate_pen.js';

export const DESIGNS = [
  { value: 'classic', label: 'Classic' },
  { value: 'sport', label: 'Sport' },
  { value: 'ring', label: 'Ring' },
  { value: 'segments', label: 'Segments' },
  { value: 'vintage', label: 'Vintage' },
  { value: 'zones', label: 'Zones' },
  { value: 'peak', label: 'Peak' },
  { value: 'middle', label: 'From the middle' },
  { value: 'picture', label: 'On a picture' },
  { value: 'swell', label: 'Swell' },
  { value: 'rays', label: 'Rays' },
  { value: 'level', label: 'Level' },
  { value: 'rolling', label: 'Rolling scale' },
  { value: 'limit', label: 'Limit mark' },
  { value: 'rings', label: 'Two rings' },
  { value: 'halves', label: 'Half rings' },
  { value: 'gear', label: 'Gear and blocks' },
  { value: 'trio', label: 'Three small rings' },
  { value: 'bars', label: 'Bars' },
  { value: 'quarters', label: 'Four quarters' },
];

// The values of a design with more than one: where each is, and the colour of its meter (or of its
// number, when it has none).
export const DESIGN_PARTS = {
  rings: [['Outer ring, large number', '#D85A30'], ['Inner ring', '#85B7EB']],
  halves: [['Large number', '#FFFFFF'], ['Left', '#85B7EB'], ['Right', '#D85A30']],
  gear: [['Blocks', '#D85A30'], ['Large number', '#FFFFFF']],
  trio: [['Top', '#85B7EB'], ['Left', '#D85A30'], ['Right', '#D1D1D1']],
  bars: [['Left', '#D85A30'], ['Middle', '#D85A30'], ['Right', '#D85A30']],
  quarters: [['Number in the middle', '#FFFFFF'], ['Top left', '#85B7EB'], ['Top right', '#D85A30'], ['Bottom right', '#D1D1D1'], ['Bottom left', '#F0997B']],
};
export const partColor = (design, i) => DESIGN_PARTS[design]?.[i]?.[1] || '#FFFFFF';

export const ARCS = [
  { value: 'auto', label: 'Auto' }, { value: '270', label: '270°' }, { value: '240', label: '240°' },
  { value: '180', label: '180°' },
];
export const THICKNESS = [{ value: 'thin', label: 'Thin' }, { value: 'normal', label: 'Normal' }, { value: 'thick', label: 'Thick' }];
const THICK_IDS = THICKNESS.map((t) => t.value);

// Every colour a gauge can have, in the order the look editor shows them.
export const COLOR_ROLES = [
  { role: 'face', label: 'Dial' }, { role: 'rim', label: 'Rim' }, { role: 'track', label: 'Empty arc' },
  { role: 'low', label: 'Low zone' }, { role: 'fill', label: 'Fill' }, { role: 'high', label: 'High zone' },
  { role: 'major', label: 'Major ticks' }, { role: 'minor', label: 'Minor ticks' },
  { role: 'numbers', label: 'Scale numbers' }, { role: 'needle', label: 'Needle' }, { role: 'tip', label: 'Needle tip' },
  { role: 'hub', label: 'Hub' }, { role: 'digits', label: 'Digits' }, { role: 'label', label: 'Label' },
  { role: 'unit', label: 'Unit' },
];
// What they are called in a design that has something else there.
const ROLE_LABELS = {
  zones: { fill: 'Middle zone', needle: 'Pointer' }, peak: { tip: 'Highest or lowest' }, middle: { needle: 'Mark in the middle' },
  rays: { needle: 'Pointer', track: 'Empty rays', fill: 'Filled rays' },
  gear: { track: 'Empty blocks' }, trio: { track: 'Empty arcs' }, halves: { track: 'Empty arcs' }, quarters: { track: 'Empty arcs' },
  rings: { track: 'Empty arcs' }, bars: { track: 'Empty bars' },
  level: { track: 'Edge of the glass', fill: 'Liquid', tip: 'Surface' }, rolling: { track: 'Line', needle: 'Pointer' },
  limit: { low: 'Line while cold', tip: 'Limit while cold' },
  gmeter: { major: 'Outer circle', minor: 'Inner circle and cross', fill: 'Trail', needle: 'Ball', digits: 'G-forces together', label: 'Most in each direction' },
  graph: { major: 'Dashed line', fill: 'Line', digits: 'Number' },
  map: { track: 'Empty cells', low: 'Rich', fill: 'Good', high: 'Lean', numbers: 'Numbers along the sides', needle: 'Dot', digits: 'Large number' },
};

// Defaults per design. A colour is "#RRGGBB", "none" (the dial only: see-through) or a theme
// colour ("@label": the theme's label colour), so Classic follows the theme as it always did.
// Segments call the lit blocks "fill" and the unlit ones "track".
export const DESIGN_DEFAULTS = {
  classic: {
    minorTicks: true,
    colors: {
      face: 'none', rim: '@label', major: '@unit', minor: '@label', numbers: '@unit', needle: '@needle', hub: '@needle',
      digits: '@value', label: '@label', unit: '@unit',
    },
  },
  sport: {
    minorTicks: true,
    colors: {
      face: '#0B0B0E', rim: '#E0262C', major: '#F4F4F4', minor: '#8C8C8C', numbers: '#FFFFFF', needle: '#FF6A1A',
      tip: '#FFE45C', hub: '#2C2C30', digits: '#FFFFFF', label: '#9C9C9C', unit: '#CCCCCC',
    },
  },
  ring: {
    minorTicks: false,
    colors: {
      face: 'none', track: '#25313B', fill: '#1FC8F0', major: '#5A6670', minor: '#3C464E', numbers: '#8E9AA4',
      digits: '#FFFFFF', label: '#8E9AA4', unit: '#BAC4CC',
    },
  },
  segments: {
    minorTicks: false,
    colors: {
      face: 'none', track: '#1C2A21', fill: '#3BE36C', major: '#4C5C52', minor: '#33423A', numbers: '#80A88C',
      digits: '#FFFFFF', label: '#80A88C', unit: '#B2CABA',
    },
  },
  vintage: {
    minorTicks: true,
    colors: {
      face: '#EEE4CC', rim: '#BDB8AC', major: '#2B2521', minor: '#4E443D', numbers: '#2B2521', needle: '#1F1B19',
      tip: '#B3271C', hub: '#3B342F', digits: '#2B2521', label: '#5C5047', unit: '#5C5047',
    },
  },
  zones: plate({ low: '#378ADD', fill: '#D1D1D1', high: '#E24B4A', needle: '#FFFFFF' }),
  peak: plate({ track: '#2C2C2C', fill: '#378ADD', tip: '#F0997B' }),
  middle: plate({ track: '#2C2C2C', fill: '#85B7EB', needle: '#FFFFFF' }),
  picture: { ...plate({ face: 'none', track: '#000000', fill: '#F0997B', label: '#FFFFFF' }), opacity: { track: 45 } },
  swell: plate({ track: '#2C2C2C', fill: '#D85A30' }),
  rays: plate({ track: '#444444', fill: '#85B7EB', needle: '#FFFFFF' }),
  level: plate({ track: '#2C2C2C', fill: '#0C447C', tip: '#85B7EB' }),
  rolling: plate({ track: '#2C2C2C', major: '#FFFFFF', minor: '#878787', numbers: '#B3B3B3', needle: '#F0997B' }, true),
  limit: plate({ track: '#2C2C2C', low: '#85B7EB', fill: '#378ADD', tip: '#E24B4A' }),
  // The colours of their values are the item's own (DESIGN_PARTS).
  rings: parts({ digits: '#FFFFFF' }),
  halves: parts(),
  gear: parts(),
  trio: parts({ digits: '#FFFFFF' }),
  bars: parts({ digits: '#FFFFFF' }),
  quarters: parts(),
  // No gauges (PANEL_IDS).
  gmeter: panel({ major: '#5E5E5E', minor: '#444444', fill: '#993C1D', needle: '#F0997B' }),
  graph: panel({ major: '#878787', fill: '#F0997B' }),
  map: panel({ track: '#242424', low: '#2F7DE1', fill: '#2E9E4F', high: '#E8472B', numbers: '#B3B3B3', needle: '#FFFFFF' }),
};

// The defaults of a design on a plate: what they all have, and `colors` of its own.
function plate(colors, minorTicks = false) {
  return {
    minorTicks,
    colors: { face: '#000000', rim: '#5E5E5E', digits: '#FFFFFF', label: '#B3B3B3', unit: '#FFFFFF', ...colors },
  };
}

function panel(colors) {
  return { minorTicks: false, colors: { face: '#000000', rim: '#5E5E5E', digits: '#FFFFFF', label: '#B3B3B3', ...colors } };
}

function parts(colors) {
  return { minorTicks: false, colors: { face: '#000000', rim: '#5E5E5E', track: '#2C2C2C', label: '#B3B3B3', ...colors } };
}

const roleLabel = (design, { role, label }) => ROLE_LABELS[design]?.[role] || (role === 'face' && hasPlate(design) ? 'Plate' : label);

// The colours a design uses, in editor order.
export function designRoles(design) {
  const colors = DESIGN_DEFAULTS[designOf({ design })].colors;
  return COLOR_ROLES.filter((c) => c.role in colors).map((c) => ({ ...c, label: roleLabel(design, c) }));
}

// A needle or a pointer whose thickness can be chosen.
export const hasNeedle = (design) => ['classic', 'sport', 'vintage', 'zones', 'rays', 'rolling'].includes(design);
// An arc or blocks whose thickness can be chosen.
export const hasBand = (design) => designValues(design) > 1 || ['ring', 'segments', 'zones', 'peak', 'middle', 'picture', 'swell', 'rays', 'limit', 'graph'].includes(design);
// Ticks with numbers, and an arc to choose.
export const hasTicks = (design) => !hasPlate(design) || design === 'rolling';
export const hasArc = (design) => !['gmeter', 'graph', 'map', 'level', 'rolling', 'halves', 'trio', 'bars', 'quarters'].includes(design);
// Whether a part can let through what lies behind it: the dial, and the empty part of a band.
export const hasOpacity = (design, role) => (role === 'face' || role === 'track') && role in DESIGN_DEFAULTS[design].colors;
// And whether it can be left out ("none"): those, and the rim of a plate.
export const canLeaveOut = (design, role) => hasOpacity(design, role) || (role === 'rim' && hasPlate(design));
export const defaultOpacity = (design, role) => DESIGN_DEFAULTS[design].opacity?.[role] ?? 100;

// A look with every field set: the stored fields over the design's defaults. Colours that
// equal the default are left out of `colors`, so two looks compare by their fields.
export function normalizeLook(look) {
  const design = designOf(look);
  const def = DESIGN_DEFAULTS[design];
  const l = look && typeof look === 'object' ? look : {};
  const out = {
    design,
    arc: ARC_IDS.includes(String(l.arc)) ? String(l.arc) : 'auto',
    scaleNumbers: l.scaleNumbers !== false,
    minorTicks: typeof l.minorTicks === 'boolean' ? l.minorTicks : def.minorTicks,
    needle: THICK_IDS.includes(l.needle) ? l.needle : 'normal',
    band: THICK_IDS.includes(l.band) ? l.band : 'normal',
    colors: {},
  };
  for (const role of Object.keys(def.colors)) {
    const c = l.colors && l.colors[role];
    const ok = HEX.test(c || '') || (c === 'none' && canLeaveOut(design, role));
    if (ok && c.toUpperCase() !== def.colors[role].toUpperCase()) out.colors[role] = c === 'none' ? 'none' : c.toUpperCase();
  }
  out.opacity = {};
  for (const role of ['face', 'track']) {
    if (!hasOpacity(design, role)) continue;
    const o = l.opacity && l.opacity[role];
    out.opacity[role] = Number.isFinite(o) ? Math.max(1, Math.min(100, Math.round(o))) : defaultOpacity(design, role);
  }
  return out;
}

// The look as display.json stores it: the design and what differs from its defaults; null for
// Classic with every default (nothing to store).
export function storedLook(look) {
  const n = normalizeLook(look);
  const def = DESIGN_DEFAULTS[n.design];
  const out = { design: n.design };
  if (n.arc !== 'auto') out.arc = n.arc;
  if (!n.scaleNumbers) out.scaleNumbers = false;
  if (n.minorTicks !== def.minorTicks) out.minorTicks = n.minorTicks;
  if (n.needle !== 'normal' && hasNeedle(n.design)) out.needle = n.needle;
  if (n.band !== 'normal' && hasBand(n.design)) out.band = n.band;
  if (Object.keys(n.colors).length) out.colors = { ...n.colors };
  const opacity = Object.entries(n.opacity).filter(([role, o]) => o !== defaultOpacity(n.design, role));
  if (opacity.length) out.opacity = Object.fromEntries(opacity);
  return Object.keys(out).length === 1 && n.design === 'classic' ? null : out;
}

// The look of an item that is no gauge (`design` of PANEL_IDS), as it is stored: without its design, as there
// is no choice. null with every default.
export function storedPanelLook(look, design) {
  const { design: _, ...rest } = storedLook({ ...look, design });
  return Object.keys(rest).length ? rest : null;
}

export function sameLook(a, b) {
  return JSON.stringify(storedLook(a)) === JSON.stringify(storedLook(b));
}

// The colour of `role` in a look: "#RRGGBB", or null for a see-through dial. `theme` gives
// the theme colours ("@label" and so on).
export function lookColor(look, role, theme) {
  const n = normalizeLook(look);
  const c = n.colors[role] || DESIGN_DEFAULTS[n.design].colors[role];
  if (!c || c === 'none') return null;
  if (c[0] === '@') return (theme && HEX.test(theme[c.slice(1)] || '') ? theme[c.slice(1)] : '#FFFFFF').toUpperCase();
  return c.toUpperCase();
}

// Every colour of a look, resolved: { face, rim, ... } ("#RRGGBB" or null).
export function lookColors(look, theme) {
  const out = {};
  for (const { role } of COLOR_ROLES) out[role] = lookColor(look, role, theme);
  return out;
}

const NEEDLE_K = { thin: 0.6, normal: 1, thick: 1.6 };
const BAND_K = { thin: 0.08, normal: 0.13, thick: 0.19 };

// Major intervals and minor ticks per major interval, per design.
export function designTicks(design, scale, r) {
  if (design === 'sport') return gaugeTicks(scale, r >= 150 ? 8 : (r >= 80 ? 6 : 4));
  const t = gaugeTicks(scale, gaugeMaxIntervals(r));
  if (design === 'vintage' && t.minors > 1) t.minors *= 2;  // many fine ticks
  return t;
}

// The number of blocks of a Segments dial, and the gap between them (degrees).
export function segmentCount(g, look) {
  const band = BAND_K[normalizeLook(look).band] * g.r;
  const mid = g.r - 1 - band / 2;
  const n = Math.round(((g.sweep * Math.PI) / 180) * mid / (band * 0.9));
  return Math.max(10, Math.min(48, n));
}

export function segmentAngles(g, n, i) {
  const pitch = g.sweep / n;
  const gap = pitch * 0.22;
  return [g.start + pitch * i + gap / 2, g.start + pitch * (i + 1) - gap / 2];
}

// Blocks lit at `fraction` of the scale.
export const segmentsLit = (fraction, n) => Math.max(0, Math.min(n, Math.round(fraction * n)));

// The rim of the Sport and Vintage dials.
const rimWidth = (r, sport) => Math.max(3, r * (sport ? 0.07 : 0.075));

// The face of a dial, if it has one: a disc, or for a half dial the D shape (semicircle and the box
// under it).
function faceShapes(g, rOuter, rDisc, color, out) {
  if (!color) return;
  if (!g.half) {
    out.push({ k: 'disc', x: g.cx, y: g.cy, r: rDisc, color, veil: 'face' });
    return;
  }
  const bottom = g.cy + g.bottom * g.r - 1;
  out.push({ k: 'arc', r0: rOuter, r1: 0, a0: 180, a1: 360, color, veil: 'face' });
  out.push({ k: 'rect', x: g.cx - rOuter, y: g.cy, w: 2 * rOuter, h: bottom - g.cy - (g.r - rOuter), color, veil: 'face' });
}

function dRim(g, w, color, out) {
  const bottom = g.cy + g.bottom * g.r - 1;
  out.push({ k: 'arc', r0: g.r, r1: g.r - w, a0: 180, a1: 360, color });
  out.push({ k: 'rect', x: g.cx - g.r, y: g.cy, w, h: bottom - g.cy, color });
  out.push({ k: 'rect', x: g.cx + g.r - w, y: g.cy, w, h: bottom - g.cy, color });
  out.push({ k: 'rect', x: g.cx - g.r, y: bottom - w, w: 2 * g.r, h: w, color });
}

// Ticks of a scale from `outer` inwards and the numbers inside them.
function scaleShapes(g, n, c, scale, t, {
  outer, majorLen, minorLen, majorW, minorW, numSize, font, x1000Y,
}, out) {
  if (t.majors > 0) {
    const minorStep = t.step / t.minors;
    const firstMinor = Math.ceil((scale.min - t.first) / minorStep - 1e-4);
    const lastMinor = Math.floor((scale.max - t.first) / minorStep + 1e-4);
    for (let i = firstMinor; i <= lastMinor; i++) {
      const major = i >= 0 && i % t.minors === 0 && i / t.minors < t.majors;
      if (!major && (t.minors <= 1 || !n.minorTicks)) continue;
      const a = gaugeAngle(g, gaugeFraction(t.first + i * minorStep, scale));
      const p0 = gaugePoint(g, a, outer);
      const p1 = gaugePoint(g, a, outer - (major ? majorLen : minorLen) + 1);
      const w = major ? majorW : minorW;
      out.push({ k: 'line', x0: p0.x, y0: p0.y, x1: p1.x, y1: p1.y, t0: w, t1: w, color: major ? c.major : c.minor });
    }
  }
  if (n.scaleNumbers && gaugeTickLabels(g.r) && t.majors > 0) {
    for (let k = 0; k < t.majors; k++) {
      const v = t.first + k * t.step;
      out.push({
        k: 'num', a: gaugeAngle(g, gaugeFraction(v, scale)), rIn: outer + 1 - majorLen, size: numSize,
        text: gaugeTickText(t, v), color: c.numbers, font,
      });
    }
    if (t.divisor === 1000 && x1000Y !== null) {
      out.push({ k: 'text', x: g.cx, y: x1000Y, size: font === 'sansBold' ? numSize * 0.6 : numSize, text: 'x1000', color: c.numbers, font });
    }
  }
}

// The static part of a dial: what is drawn once and kept (face, rim, zones, ticks, numbers).
// `c`: lookColors(); `zones`: from gaugeZones(). The label and digits are drawn by the
// renderer in geometry's boxes. For a design on a plate `scale` is the list of values it shows
// (gauge_plate.js), and there are no `zones`.
export function dialShapes(g, look, c, scale, zones) {
  const n = normalizeLook(look);
  if (hasPlate(n.design)) return plateDial(g, n, c, scale);
  const { r } = g;
  const out = [];
  const t = designTicks(n.design, scale, r);
  const end = g.start + g.sweep;
  const base = c.face || '#000000';
  if (n.design === 'classic') {
    faceShapes(g, r, r, c.face, out);
    for (const z of zones) {
      out.push({ k: 'arc', r0: r, r1: r * 0.9, a0: gaugeAngle(g, z.from), a1: gaugeAngle(g, z.to), color: z.color });
    }
    const edge = Math.max(2, Math.round(r * 0.018));
    out.push({ k: 'arc', r0: Math.round(r), r1: Math.round(r) - edge, a0: g.start, a1: end, color: c.rim });
    scaleShapes(g, n, c, scale, t, {
      outer: r - 1, majorLen: r * 0.13, minorLen: r * 0.065, majorW: Math.max(1, r * 0.012),
      minorW: Math.max(0.6, r * 0.006), numSize: Math.max(8, r * 0.1), font: 'sans', x1000Y: g.cy - r * 0.38,
    }, out);
    return out;
  }
  if (n.design === 'sport' || n.design === 'vintage') {
    const sport = n.design === 'sport';
    const rimW = rimWidth(r, sport);
    faceShapes(g, r - rimW, r - rimW + 0.5, c.face, out);
    if (g.half) {
      dRim(g, rimW, c.rim, out);
      if (!sport) out.push({ k: 'arc', r0: r - rimW * 0.5, r1: r - rimW, a0: 180, a1: 360, color: mixColor(c.rim, '#000000', 0.35) });
    } else {
      if (sport) {
        out.push({ k: 'arc', r0: r, r1: r - rimW, a0: 0, a1: 360, color: c.rim });
      } else {
        out.push({ k: 'arc', r0: r, r1: r - rimW * 0.5, a0: 0, a1: 360, color: c.rim });
        out.push({ k: 'arc', r0: r - rimW * 0.5, r1: r - rimW, a0: 0, a1: 360, color: mixColor(c.rim, '#000000', 0.35) });
      }
    }
    const so = r - rimW - r * (sport ? 0.02 : 0.05);
    if (sport) {
      for (const z of zones) {
        out.push({ k: 'arc', r0: r - rimW - r * 0.025, r1: r - rimW - r * 0.095, a0: gaugeAngle(g, z.from), a1: gaugeAngle(g, z.to), color: z.color });
      }
      scaleShapes(g, n, c, scale, t, {
        outer: so, majorLen: r * 0.15, minorLen: r * 0.06, majorW: Math.max(1.2, r * 0.016), minorW: Math.max(0.6, r * 0.006),
        numSize: Math.max(9, r * 0.15), font: 'sansBold', x1000Y: g.cy - r * 0.36,
      }, out);
    } else {
      for (const z of zones) {
        out.push({ k: 'arc', r0: so - r * 0.008, r1: so - r * 0.05, a0: gaugeAngle(g, z.from), a1: gaugeAngle(g, z.to), color: z.color });
      }
      out.push({ k: 'arc', r0: so, r1: so - Math.max(1, r * 0.006), a0: g.start, a1: end, color: c.major });
      scaleShapes(g, n, c, scale, t, {
        outer: so, majorLen: r * 0.11, minorLen: r * 0.045, majorW: Math.max(0.9, r * 0.009), minorW: Math.max(0.5, r * 0.004),
        numSize: Math.max(8, r * 0.12), font: 'serif', x1000Y: g.cy - r * 0.36,
      }, out);
    }
    return out;
  }
  // Ring and Segments: a band with the ticks inside it.
  const band = BAND_K[n.band] * r;
  const rOut = r - 1;
  const rIn = rOut - band;
  faceShapes(g, r, r, c.face, out);
  if (n.design === 'ring') {
    if (c.track) out.push({ k: 'arc', r0: rOut, r1: rIn, a0: g.start, a1: end, color: c.track, caps: [true, true], veil: 'track' });
    for (const z of zones) {
      out.push({
        k: 'arc', r0: rOut, r1: rIn, a0: gaugeAngle(g, z.from), a1: gaugeAngle(g, z.to), color: mixColor(z.color, base, 0.65),
        caps: [z.from <= 0, z.to >= 1],
      });
    }
  } else {
    const count = segmentCount(g, n);
    for (let i = 0; i < count; i++) {
      const [a0, a1] = segmentAngles(g, count, i);
      const z = zoneAt(zones, (i + 0.5) / count);
      if (!z && !c.track) continue;
      out.push({ k: 'arc', r0: rOut, r1: rIn, a0, a1, color: z ? mixColor(z.color, base, 0.72) : c.track, block: i, ...(z ? {} : { veil: 'track' }) });
    }
  }
  const outer = rIn - r * 0.035;
  scaleShapes(g, n, c, scale, t, {
    outer, majorLen: r * 0.07, minorLen: r * 0.035, majorW: Math.max(1, r * 0.01), minorW: Math.max(0.6, r * 0.005),
    numSize: Math.max(8, r * 0.09), font: 'sans', x1000Y: g.half ? null : g.cy - r * 0.42,  // no room in a half band: the label says it
  }, out);
  return out;
}

// What moves with the value at `fraction` (0..1, or null: no fresh value): the needle and
// hub, the filled part of a Ring, or the lit blocks of Segments. `alert`: the alert colour
// that replaces the needle's or fill's colour, or null. `stale`: the colour without a value.
// For a design on a plate `zones` is the list of values it shows, and there is no `fraction`.
export function valueShapes(g, look, c, zones, fraction, { alert = null, stale = '#424242', background = '#000000' } = {}) {
  const n = normalizeLook(look);
  if (hasPlate(n.design)) return plateValue(g, n, c, zones, { stale, background });
  const { r } = g;
  const out = [];
  const fresh = fraction !== null && fraction !== undefined && Number.isFinite(fraction);
  const f = fresh ? Math.max(0, Math.min(1, fraction)) : 0;
  const a = gaugeAngle(g, f);
  const k = NEEDLE_K[n.needle];
  if (n.design === 'classic') {
    const color = !fresh ? stale : (alert || c.needle);
    const tip = gaugePoint(g, a, r * 0.86);
    const tail = gaugePoint(g, a + 180, r * 0.10);
    const w = Math.max(1.5, r * 0.03) * k;
    out.push({ k: 'line', x0: tail.x, y0: tail.y, x1: tip.x, y1: tip.y, t0: w, t1: Math.max(0.8, w * 0.3), color });
    const hub = Math.max(3, Math.round(r * 0.075));
    out.push({ k: 'disc', x: g.cx, y: g.cy, r: hub, color: !fresh || alert ? color : c.hub });
    if (hub >= 6) out.push({ k: 'disc', x: g.cx, y: g.cy, r: Math.floor(hub / 3), color: c.face || background, hole: true, veil: 'face' });
    return out;
  }
  if (n.design === 'sport' || n.design === 'vintage') {
    const sport = n.design === 'sport';
    const rimW = rimWidth(r, sport);
    const so = r - rimW - r * (sport ? 0.02 : 0.05);
    const len = so - r * (sport ? 0.02 : 0.01);
    const color = !fresh ? stale : (alert || c.needle);
    const tipColor = !fresh ? stale : (alert || c.tip);
    const tip = gaugePoint(g, a, len);
    const tail = gaugePoint(g, a + 180, r * (sport ? 0.18 : 0.22));
    const w = Math.max(sport ? 1.5 : 1.1, r * (sport ? 0.022 : 0.014)) * k;
    const tw = Math.max(sport ? 0.8 : 0.6, w * (sport ? 0.3 : 0.4));
    out.push({ k: 'line', x0: tail.x, y0: tail.y, x1: tip.x, y1: tip.y, t0: w, t1: tw, color });
    const from = gaugePoint(g, a, len * (sport ? 0.72 : 0.78));
    out.push({ k: 'line', x0: from.x, y0: from.y, x1: tip.x, y1: tip.y, t0: w * (sport ? 0.62 : 0.8), t1: tw, color: tipColor });
    if (sport) {
      if (fresh) out.push({ k: 'disc', x: tip.x, y: tip.y, r: Math.max(2, w * 1.5), color: mixColor(tipColor, c.face || background, 0.5) });
      out.push({ k: 'disc', x: tip.x, y: tip.y, r: Math.max(1.2, w * 0.8), color: tipColor });
      out.push({ k: 'disc', x: g.cx, y: g.cy, r: Math.max(3, r * 0.09), color: c.hub });
      out.push({ k: 'disc', x: g.cx, y: g.cy, r: Math.max(1.5, r * 0.035), color });
    } else {
      out.push({ k: 'disc', x: tail.x, y: tail.y, r: Math.max(2.5, r * 0.05), color });
      out.push({ k: 'disc', x: g.cx, y: g.cy, r: Math.max(3, r * 0.06), color: c.hub });
      out.push({ k: 'disc', x: g.cx, y: g.cy, r: Math.max(1.2, r * 0.022), color: c.rim });
    }
    return out;
  }
  const band = BAND_K[n.band] * r;
  const rOut = r - 1;
  const rIn = rOut - band;
  if (n.design === 'ring') {
    if (!fresh || f < 0.002) return out;
    for (const [f0, f1, z] of zonePieces(zones, 0, f)) {
      out.push({
        k: 'arc', r0: rOut, r1: rIn, a0: gaugeAngle(g, f0), a1: gaugeAngle(g, f1), color: alert || (z ? z.color : c.fill),
        caps: [f0 === 0, f1 === f],
      });
    }
    return out;
  }
  const count = segmentCount(g, n);
  const lit = fresh ? segmentsLit(f, count) : 0;
  for (let i = 0; i < lit; i++) {
    const [a0, a1] = segmentAngles(g, count, i);
    const z = zoneAt(zones, (i + 0.5) / count);
    out.push({ k: 'arc', r0: rOut, r1: rIn, a0, a1, color: alert || (z ? z.color : c.fill), block: i });
  }
  return out;
}

// The default look of the Display tab when display.json has none.
// The mark of the highest or the lowest value at `fraction` (0..1): a wedge that points inwards
// from the edge of the scale, or on a Ring or Segments a line across the band. With an edge in
// the colour behind it, so it shows on a zone and on the filled part too.
export function peakShapes(g, look, c, fraction, { background = '#000000' } = {}) {
  const n = normalizeLook(look);
  const { r } = g;
  const a = gaugeAngle(g, Math.max(0, Math.min(1, fraction)));
  let from = r;
  let to;
  let w0;
  let w1;
  let color;
  if (hasBand(n.design)) {
    from = r - 1;
    to = from - BAND_K[n.band] * r - r * 0.04;
    w0 = w1 = Math.max(1.5, r * 0.016);
    color = c.digits;
  } else {
    const sport = n.design === 'sport';
    if (n.design !== 'classic') from = r - rimWidth(r, sport) - r * (sport ? 0.02 : 0.05);
    to = from - r * 0.2;
    w0 = Math.max(2.5, r * 0.045);
    w1 = 0.5;
    color = n.design === 'classic' ? c.needle : c.tip;
  }
  const edge = Math.max(1, r * 0.012);
  const p0 = gaugePoint(g, a, from);
  const p1 = gaugePoint(g, a, to);
  const line = (more, col, rest) => ({ k: 'line', x0: p0.x, y0: p0.y, x1: p1.x, y1: p1.y, t0: w0 + more, t1: w1 + more, color: col, ...rest });
  return [line(edge, c.face || background, { veil: 'face' }), line(0, color)];
}

export const DEFAULT_LOOK = { design: 'classic' };
export { DESIGN_IDS };
