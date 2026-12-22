// The shapes of a gauge (model/gauge_design.js, model/gauge_plate.js) as SVG elements.

import { svg } from '../ui.js';
import { gaugePoint } from '../model/gauge.js';

export const f1 = (v) => Math.round(v * 10) / 10;
const FONTS = {
  sans: 'font-family:system-ui,sans-serif;font-weight:500',
  sansBold: 'font-family:system-ui,sans-serif;font-weight:800',
  serif: 'font-family:Georgia,"Times New Roman",serif;font-weight:600',
};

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

// The same band with an inner radius that goes from r1 to r2.
function swellPath(cx, cy, r0, r1, r2, a0, a1) {
  const n = Math.max(2, Math.ceil((a1 - a0) / 3));
  const pts = [];
  for (let i = 0; i <= n; i++) pts.push(polar(cx, cy, r0, a0 + ((a1 - a0) * i) / n));
  for (let i = n; i >= 0; i--) pts.push(polar(cx, cy, r1 + ((r2 - r1) * i) / n, a0 + ((a1 - a0) * i) / n));
  return `M${pts.map((p) => `${f1(p[0])} ${f1(p[1])}`).join('L')}Z`;
}

// What of a disc lies between the heights y0 and y1.
function slicePath(cx, cy, r, y0, y1) {
  const top = Math.max(-r, y0 - cy);
  const bottom = Math.min(r, y1 - cy);
  if (bottom <= top) return '';
  const w0 = Math.sqrt(Math.max(0, r * r - top * top));
  const w1 = Math.sqrt(Math.max(0, r * r - bottom * bottom));
  const side = (x, y, sweep) => `A${f1(r)} ${f1(r)} 0 0 ${sweep} ${f1(cx + x)} ${f1(cy + y)}`;
  // Each side goes over the widest place of the disc, when that lies in it.
  const wide = top < 0 && bottom > 0;
  return `M${f1(cx - w0)} ${f1(cy + top)}L${f1(cx + w0)} ${f1(cy + top)}${wide ? side(r, 0, 1) : ''}${side(w1, bottom, 1)}`
    + `L${f1(cx - w1)} ${f1(cy + bottom)}${wide ? side(-r, 0, 1) : ''}${side(-w0, top, 1)}Z`;
}

// A line that is t0 wide (half width) at one end and t1 at the other, with round ends (or flat).
function wedge(s, ox, oy, seen) {
  const x0 = s.x0 + ox;
  const y0 = s.y0 + oy;
  const x1 = s.x1 + ox;
  const y1 = s.y1 + oy;
  const len = Math.hypot(x1 - x0, y1 - y0) || 1;
  const nx = -(y1 - y0) / len;
  const ny = (x1 - x0) / len;
  const pts = [[x0 + nx * s.t0, y0 + ny * s.t0], [x1 + nx * s.t1, y1 + ny * s.t1], [x1 - nx * s.t1, y1 - ny * s.t1], [x0 - nx * s.t0, y0 - ny * s.t0]];
  const line = svg('polygon', { points: pts.map((p) => `${f1(p[0])},${f1(p[1])}`).join(' '), fill: s.color, ...seen });
  if (s.flat) return [line];
  return [
    line,
    svg('circle', { cx: f1(x0), cy: f1(y0), r: f1(s.t0), fill: s.color }),
    svg('circle', { cx: f1(x1), cy: f1(y1), r: f1(s.t1), fill: s.color }),
  ];
}

// SVG elements of shapes, placed at (ox, oy). `opacity`: { face, track } in percent, for the shapes
// that let through what lies behind them (their `veil`).
export function shapesSvg(shapes, g, ox, oy, opacity = {}) {
  const out = [];
  for (const s of shapes) {
    if (!s.color) continue;
    const cx = (s.x ?? g.cx) + ox;
    const cy = (s.y ?? g.cy) + oy;
    const share = opacity[s.veil] ?? 100;
    const seen = share < 100 ? { 'fill-opacity': share / 100 } : {};
    if (s.k === 'arc') {
      const swells = s.r2 !== undefined && Math.abs(s.r2 - s.r1) > 0.01;
      const d = swells ? swellPath(cx, cy, s.r0, s.r1, s.r2, s.a0, s.a1) : arcPath(cx, cy, s.r0, s.r1, s.a0, s.a1);
      out.push(svg('path', { d, fill: s.color, 'fill-rule': 'evenodd', ...seen }));
      const mid = (s.r0 + s.r1) / 2;
      const cap = (s.r0 - s.r1) / 2;
      (s.caps || []).forEach((on, i) => {
        if (!on) return;
        const [x, y] = polar(cx, cy, mid, i ? s.a1 : s.a0);
        out.push(svg('circle', { cx: f1(x), cy: f1(y), r: f1(cap), fill: s.color }));
      });
    } else if (s.k === 'disc' && s.cut) {
      out.push(svg('path', { d: slicePath(cx, cy, s.r, s.y0 + oy, s.y1 + oy), fill: s.color }));
    } else if (s.k === 'disc') {
      out.push(svg('circle', { cx: f1(cx), cy: f1(cy), r: f1(s.r), fill: s.color, ...seen }));
    } else if (s.k === 'line') {
      out.push(...wedge(s, ox, oy, s.plate ? seen : {}));
    } else if (s.k === 'rect') {
      out.push(svg('rect', { x: f1(s.x + ox), y: f1(s.y + oy), width: f1(Math.max(0, s.w)), height: f1(Math.max(0, s.h)), fill: s.color, ...seen }));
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

