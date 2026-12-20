// Draws an analog gauge in an SVG preview the way the dashboard draws it on the screen
// (src/display/widgets/value_widget_gauge.cpp): the shapes of model/gauge_design.js, in the
// geometry of model/gauge.js.

import { svg } from '../ui.js';
import { gaugeFraction, gaugeGeometry, gaugePoint } from '../model/gauge.js';
import {
  DEFAULT_LOOK, dialShapes, hasBand, lookColors, normalizeLook, peakShapes, valueShapes,
} from '../model/gauge_design.js';

const f1 = (v) => Math.round(v * 10) / 10;
const FONTS = {
  sans: 'font-family:system-ui,sans-serif;font-weight:500',
  sansBold: 'font-family:system-ui,sans-serif;font-weight:800',
  serif: 'font-family:Georgia,"Times New Roman",serif;font-weight:600',
};

let clipSeq = 0;

function polar(cx, cy, r, a) {
  const rad = (a * Math.PI) / 180;
  return [cx + r * Math.cos(rad), cy + r * Math.sin(rad)];
}

// An annular sector from radius r0 (outer) to r1 (inner); r1 0 is a pie slice.
function arcPath(cx, cy, r0, r1, a0, a1) {
  const sweep = a1 - a0;
  if (sweep >= 359.99) {
    const o = [polar(cx, cy, r0, 0), polar(cx, cy, r0, 180)];
    let d = `M${f1(o[0][0])} ${f1(o[0][1])}A${f1(r0)} ${f1(r0)} 0 1 1 ${f1(o[1][0])} ${f1(o[1][1])}A${f1(r0)} ${f1(r0)} 0 1 1 ${f1(o[0][0])} ${f1(o[0][1])}Z`;
    if (r1 > 0) {
      const i = [polar(cx, cy, r1, 0), polar(cx, cy, r1, 180)];
      d += `M${f1(i[0][0])} ${f1(i[0][1])}A${f1(r1)} ${f1(r1)} 0 1 0 ${f1(i[1][0])} ${f1(i[1][1])}A${f1(r1)} ${f1(r1)} 0 1 0 ${f1(i[0][0])} ${f1(i[0][1])}Z`;
    }
    return d;
  }
  const large = sweep > 180 ? 1 : 0;
  const p0 = polar(cx, cy, r0, a0);
  const p1 = polar(cx, cy, r0, a1);
  if (r1 <= 0) {
    return `M${f1(cx)} ${f1(cy)}L${f1(p0[0])} ${f1(p0[1])}A${f1(r0)} ${f1(r0)} 0 ${large} 1 ${f1(p1[0])} ${f1(p1[1])}Z`;
  }
  const q1 = polar(cx, cy, r1, a1);
  const q0 = polar(cx, cy, r1, a0);
  return `M${f1(p0[0])} ${f1(p0[1])}A${f1(r0)} ${f1(r0)} 0 ${large} 1 ${f1(p1[0])} ${f1(p1[1])}`
    + `L${f1(q1[0])} ${f1(q1[1])}A${f1(r1)} ${f1(r1)} 0 ${large} 0 ${f1(q0[0])} ${f1(q0[1])}Z`;
}

// A line that is t0 wide (half width) at one end and t1 at the other, with round ends.
function wedge(s, ox, oy) {
  const x0 = s.x0 + ox;
  const y0 = s.y0 + oy;
  const x1 = s.x1 + ox;
  const y1 = s.y1 + oy;
  const len = Math.hypot(x1 - x0, y1 - y0) || 1;
  const nx = -(y1 - y0) / len;
  const ny = (x1 - x0) / len;
  const pts = [[x0 + nx * s.t0, y0 + ny * s.t0], [x1 + nx * s.t1, y1 + ny * s.t1], [x1 - nx * s.t1, y1 - ny * s.t1], [x0 - nx * s.t0, y0 - ny * s.t0]];
  return [
    svg('polygon', { points: pts.map((p) => `${f1(p[0])},${f1(p[1])}`).join(' '), fill: s.color }),
    svg('circle', { cx: f1(x0), cy: f1(y0), r: f1(s.t0), fill: s.color }),
    svg('circle', { cx: f1(x1), cy: f1(y1), r: f1(s.t1), fill: s.color }),
  ];
}

// SVG elements of shapes, placed at (ox, oy).
export function shapesSvg(shapes, g, ox, oy) {
  const out = [];
  const cx = g.cx + ox;
  const cy = g.cy + oy;
  for (const s of shapes) {
    if (!s.color) continue;
    if (s.k === 'arc') {
      out.push(svg('path', { d: arcPath(cx, cy, s.r0, s.r1, s.a0, s.a1), fill: s.color, 'fill-rule': 'evenodd' }));
      const mid = (s.r0 + s.r1) / 2;
      const cap = (s.r0 - s.r1) / 2;
      (s.caps || []).forEach((on, i) => {
        if (!on) return;
        const [x, y] = polar(cx, cy, mid, i ? s.a1 : s.a0);
        out.push(svg('circle', { cx: f1(x), cy: f1(y), r: f1(cap), fill: s.color }));
      });
    } else if (s.k === 'disc') {
      out.push(svg('circle', { cx: f1(s.x + ox), cy: f1(s.y + oy), r: f1(s.r), fill: s.color }));
    } else if (s.k === 'line') {
      out.push(...wedge(s, ox, oy));
    } else if (s.k === 'rect') {
      out.push(svg('rect', { x: f1(s.x + ox), y: f1(s.y + oy), width: f1(Math.max(0, s.w)), height: f1(Math.max(0, s.h)), fill: s.color }));
    } else if (s.k === 'num' || s.k === 'text') {
      let x = s.x + ox;
      let y = s.y + oy;
      if (s.k === 'num') {
        const p = gaugePoint(g, s.a, s.rIn - s.size * 0.85);
        x = p.x + ox;
        y = p.y + oy;
      }
      out.push(svg('text', {
        class: 'gauge-num', x: f1(x), y: f1(y), style: `fill:${s.color};font-size:${f1(s.size)}px;${FONTS[s.font] || FONTS.sans}`,
      }, s.text));
    }
  }
  return out;
}

// Text fitted into a box, centred (as the screen fits its fonts). The colours go in `style`:
// the preview's stylesheet colours plain text and would win over a fill attribute.
function boxText(b, rect, text, color, { cls, weight = 600, family = 'system-ui,sans-serif', fill = 0.8 } = {}) {
  const size = Math.min(b.h * fill, (b.w * 0.96) / Math.max(2, text.length * 0.6));
  return svg('text', {
    class: cls, x: f1(rect.x + b.x + b.w / 2), y: f1(rect.y + b.y + b.h / 2),
    style: `fill:${color};font-size:${f1(size)}px;font-family:${family};font-weight:${weight}`,
  }, text);
}

// The dial for a value in `rect` (screen pixels). `style` "gauge" or "both" (digits in the
// dial); `look` its design (none: Classic); `theme` the theme colours; `scale` { min, max };
// `zones` from gaugeZones(); `value` where it points (default: a bit past the middle);
// `decimals` of the digits; `peak` "max" or "min": with its mark. Returns null when the rect is too small for the dial: the screen
// then shows the number.
export function gaugeSvg(rect, {
  style, look = DEFAULT_LOOK, theme = {}, scale, zones = [], label = '', unit = '', value, decimals = 0, needle, peak = '',
}) {
  const n = normalizeLook(look);
  const g = gaugeGeometry(rect.w, rect.h, style, n);
  if (!g.valid) return null;
  const c = lookColors(n, { ...theme, ...(needle && !theme.needle ? { needle } : {}) });
  const shown = Number.isFinite(value) ? value : scale.min + (scale.max - scale.min) * 0.62;
  const id = `gclip${++clipSeq}`;
  const kids = [
    svg('defs', null, svg('clipPath', { id }, svg('rect', { x: rect.x, y: rect.y, width: rect.w, height: rect.h }))),
  ];
  const parts = [...shapesSvg(dialShapes(g, n, c, scale, zones), g, rect.x, rect.y)];
  const serif = n.design === 'vintage';
  const family = serif ? 'Georgia,"Times New Roman",serif' : 'system-ui,sans-serif';
  if (g.label) {
    const text = style === 'gauge' && unit ? `${label} ${unit}` : label;
    parts.push(boxText(g.label, rect, text, c.label, { cls: 'gauge-label', weight: 500, family }));
  }
  if (style === 'both' && g.number) {
    const text = `${shown.toFixed(Math.max(0, Math.min(6, decimals | 0)))}`;
    const b = g.number;
    const unitW = unit ? Math.min(b.w * 0.3, unit.length * b.h * 0.3) : 0;
    const size = Math.min(b.h * 0.85, (b.w * 0.96 - unitW) / Math.max(2, text.length * 0.6));
    const total = text.length * size * 0.6 + (unit ? size * 0.12 + unit.length * size * 0.3 : 0);
    const x0 = rect.x + b.x + (b.w - total) / 2;
    const base = rect.y + b.y + b.h / 2 + size * 0.36;
    parts.push(svg('text', {
      class: 'gauge-digits', x: f1(x0), y: f1(base),
      style: `fill:${c.digits};font-size:${f1(size)}px;font-family:${family};font-weight:700;text-anchor:start;dominant-baseline:alphabetic`,
    }, text));
    if (unit) {
      parts.push(svg('text', {
        x: f1(x0 + text.length * size * 0.6 + size * 0.12), y: f1(base),
        style: `fill:${c.unit};font-size:${f1(size * 0.45)}px;font-family:${family};font-weight:500;text-anchor:start;dominant-baseline:alphabetic`,
      }, unit));
    }
  }
  // The needle goes over the mark of the peak, the mark over a band.
  const fraction = gaugeFraction(shown, scale);
  const behind = { background: theme.background || '#000000' };
  const marks = peak ? peakShapes(g, n, c, Math.max(0, Math.min(1, fraction + (peak === 'max' ? 0.18 : -0.3))), behind) : [];
  const moving = valueShapes(g, n, c, zones, fraction, behind);
  parts.push(...shapesSvg(hasBand(n.design) ? [...moving, ...marks] : [...marks, ...moving], g, rect.x, rect.y));
  kids.push(svg('g', { 'clip-path': `url(#${id})` }, parts));
  return svg('g', { class: 'gauge' }, kids);
}
