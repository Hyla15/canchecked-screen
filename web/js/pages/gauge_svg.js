// Draws an analog gauge in an SVG preview the way the dashboard draws it on the screen
// (src/display/widgets/value_widget_gauge.cpp), from the geometry in model/gauge.js.

import { svg } from '../ui.js';
import {
  gaugeAngle, gaugeFraction, gaugeGeometry, gaugeMaxIntervals, gaugePoint, gaugeTickLabels, gaugeTickText,
  gaugeTicks,
} from '../model/gauge.js';

const NEEDLE_LENGTH = 0.86;
const NEEDLE_TAIL = 0.10;
const HUB = 0.075;

const f1 = (v) => Math.round(v * 10) / 10;

function arcPath(g, radius, a0, a1) {
  const p0 = gaugePoint(g, a0, radius);
  const p1 = gaugePoint(g, a1, radius);
  return `M${f1(p0.x)} ${f1(p0.y)} A${f1(radius)} ${f1(radius)} 0 ${a1 - a0 > 180 ? 1 : 0} 1 ${f1(p1.x)} ${f1(p1.y)}`;
}

// The dial for a value in `rect` (screen pixels). `style` "gauge" or "both"; `scale`
// { min, max }; `zones` from gaugeZones(); `value` where the needle points (default: a bit
// past the middle); `decimals` of the digits. Returns null when the rect is too small for a
// dial: the screen then shows the number.
export function gaugeSvg(rect, {
  style, scale, zones = [], label = '', unit = '', value, decimals = 0, needle = '#FF4A1C',
}) {
  const local = gaugeGeometry(rect.w, rect.h, style);
  if (!local.valid) return null;
  const g = { ...local, cx: local.cx + rect.x, cy: local.cy + rect.y };
  const { r } = g;
  const kids = [];

  for (const z of zones) {
    kids.push(svg('path', {
      class: 'gauge-zone', d: arcPath(g, r * 0.95, gaugeAngle(g, z.from), gaugeAngle(g, z.to)),
      stroke: z.color, 'stroke-width': f1(r * 0.1),
    }));
  }
  const edge = Math.max(2, r * 0.018);
  kids.push(svg('path', { class: 'gauge-edge', d: arcPath(g, r - edge / 2, g.start, g.start + g.sweep), 'stroke-width': f1(edge) }));

  const t = gaugeTicks(scale, gaugeMaxIntervals(r));
  const majorLen = r * 0.13;
  if (t.majors > 0) {
    const ticks = [];
    const minorStep = t.step / t.minors;
    const firstMinor = Math.ceil((scale.min - t.first) / minorStep - 1e-4);
    const lastMinor = Math.floor((scale.max - t.first) / minorStep + 1e-4);
    for (let i = firstMinor; i <= lastMinor; i++) {
      const major = i >= 0 && i % t.minors === 0 && i / t.minors < t.majors;
      if (!major && t.minors <= 1) continue;
      const a = gaugeAngle(g, gaugeFraction(t.first + i * minorStep, scale));
      const p0 = gaugePoint(g, a, r - 1);
      const p1 = gaugePoint(g, a, r - (major ? majorLen : r * 0.065));
      ticks.push(svg('line', {
        class: major ? 'gauge-tick' : 'gauge-tick minor', x1: f1(p0.x), y1: f1(p0.y), x2: f1(p1.x), y2: f1(p1.y),
        'stroke-width': f1(major ? Math.max(2, r * 0.024) : Math.max(1.2, r * 0.012)),
      }));
    }
    kids.push(svg('g', null, ticks));
  }
  if (gaugeTickLabels(r) && t.majors > 0) {
    const size = Math.max(8, r * 0.1);
    const at = r - majorLen - size * 0.85;
    for (let k = 0; k < t.majors; k++) {
      const v = t.first + k * t.step;
      const p = gaugePoint(g, gaugeAngle(g, gaugeFraction(v, scale)), at);
      kids.push(svg('text', { class: 'gauge-num', x: f1(p.x), y: f1(p.y), style: `font-size:${f1(size)}px` }, gaugeTickText(t, v)));
    }
    if (t.divisor === 1000) {
      kids.push(svg('text', { class: 'gauge-num', x: f1(g.cx), y: f1(g.cy - r * 0.38), style: `font-size:${f1(size)}px` }, 'x1000'));
    }
  }

  const shown = Number.isFinite(value) ? value : scale.min + (scale.max - scale.min) * 0.62;
  if (style === 'both' && local.number) {
    const n = local.number;
    const text = `${shown.toFixed(Math.max(0, Math.min(6, decimals | 0)))}${unit ? ` ${unit}` : ''}`;
    const size = Math.min(n.h * 0.8, (n.w * 0.96) / Math.max(2, text.length * 0.6));
    kids.push(svg('text', { class: 'gauge-digits', x: f1(rect.x + n.x + n.w / 2), y: f1(rect.y + n.y + n.h / 2), style: `font-size:${f1(size)}px` }, text));
  }
  if (local.label) {
    const l = local.label;
    const text = style === 'gauge' && unit ? `${label} ${unit}` : label;
    const size = Math.min(l.h * 0.8, (l.w * 0.96) / Math.max(2, text.length * 0.6));
    kids.push(svg('text', { class: 'gauge-label', x: f1(rect.x + l.x + l.w / 2), y: f1(rect.y + l.y + l.h / 2), style: `font-size:${f1(size)}px` }, text));
  }

  const a = gaugeAngle(g, gaugeFraction(shown, scale));
  const tip = gaugePoint(g, a, r * NEEDLE_LENGTH);
  const tail = gaugePoint(g, a + 180, r * NEEDLE_TAIL);
  kids.push(svg('line', {
    class: 'gauge-needle', x1: f1(tail.x), y1: f1(tail.y), x2: f1(tip.x), y2: f1(tip.y),
    stroke: needle, 'stroke-width': f1(Math.max(3, r * 0.06)),
  }));
  kids.push(svg('circle', { class: 'gauge-hub', cx: f1(g.cx), cy: f1(g.cy), r: f1(Math.max(3, r * HUB)), fill: needle }));
  return svg('g', { class: 'gauge' }, kids);
}
