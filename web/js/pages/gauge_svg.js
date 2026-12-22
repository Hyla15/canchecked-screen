// Draws an analog gauge in an SVG preview the way the dashboard draws it on the screen
// (src/display/widgets/value_widget_gauge.cpp): the shapes of model/gauge_design.js, in the
// geometry of model/gauge.js.

import { svg } from '../ui.js';
import { readableOn } from '../model/color.js';
import { gaugeFraction, gaugeGeometry, hasPlate } from '../model/gauge.js';
import {
  DEFAULT_LOOK, dialShapes, hasBand, lookColors, normalizeLook, peakShapes, valueShapes,
} from '../model/gauge_design.js';
import { labelWithUnit, placesOnScale, plateTexts, unitBesideNumber } from '../model/gauge_plate.js';
import { f1, shapesSvg } from './shapes_svg.js';

let clipSeq = 0;

// Text fitted into a box, centred (as the screen fits its fonts). The colours go in `style`:
// the preview's stylesheet colours plain text and would win over a fill attribute.
function boxText(b, rect, text, color, { cls, weight = 600, family = 'system-ui,sans-serif', fill = 0.8 } = {}) {
  const size = Math.min(b.h * fill, (b.w * 0.96) / Math.max(2, text.length * 0.6));
  return svg('text', {
    class: cls, x: f1(rect.x + b.x + b.w / 2), y: f1(rect.y + b.y + b.h / 2),
    style: `fill:${color};font-size:${f1(size)}px;font-family:${family};font-weight:${weight}`,
  }, text);
}

const STALE = '#424242';  // plate_gauge.cpp kStale
const decimalText = (v, decimals) => v.toFixed(Math.max(0, Math.min(6, decimals | 0)));

// A design on a plate, as PlateGauge (lib/dashcore plate_gauge.cpp) shows it. `values`: what
// gaugeSvg() takes for one value, for each of them.
function plateParts(g, n, c, style, values, theme, rect) {
  const shown = values.map((v) => {
    const { min, max } = v.scale;
    const value = Number.isFinite(v.value) ? v.value : min + (max - min) * (v.sample ?? 0.62);
    const fraction = gaugeFraction(value, v.scale);
    const fresh = v.fresh !== false;
    const alert = v.alert || null;
    const peak = !v.peak || !fresh ? -1 : Math.max(0, Math.min(1, fraction + (v.peak === 'max' ? 0.18 : -0.3)));
    return { ...v, value, fraction, fresh, alert, peakAt: peak, peakValue: min + (max - min) * peak };
  });
  // An alert's colour behind a value takes the plate; what lies on it can still be read.
  const fill = shown.find((v) => v.alert && v.alert.style === 'background')?.alert.color;
  const colors = { ...c };
  if (fill) {
    for (const [role, color] of Object.entries(c)) if (color && role !== 'track') colors[role] = readableOn(color, fill);
    colors.face = fill;
  }
  const gauges = shown.map((v) => ({
    scale: v.scale, zones: v.zones || [], ...placesOnScale(v.zones || [], v), fresh: v.fresh, fraction: v.fraction, peak: v.peakAt,
    color: v.alert && v.alert.style === 'number' ? v.alert.color : null,
  }));
  const opacity = fill ? { ...n.opacity, face: 100 } : n.opacity;
  const background = theme.background || '#000000';
  const moving = valueShapes(g, n, colors, gauges, null, { background }).filter((s) => colors.face || s.veil !== 'face');
  const out = [
    ...shapesSvg(dialShapes(g, n, colors, gauges), g, rect.x, rect.y, opacity),
    ...shapesSvg(moving, g, rect.x, rect.y, opacity),
  ];
  for (const t of plateTexts(g, n, style === 'both')) {
    const v = shown[t.value];
    const beside = unitBesideNumber(v.unit || '');
    const own = v.alert && v.alert.style === 'number' ? v.alert.color : null;
    let text = '';
    let color = colors[t.color];
    if (t.what === 'number') {
      text = v.fresh ? decimalText(v.value, v.decimals) : '--';
      if (beside && v.unit) text += v.unit === '°' ? v.unit : ` ${v.unit}`;
      color = v.fresh ? own || color : STALE;
    } else if (t.what === 'peak') {
      if (v.peakAt >= 0) text = `${v.peak} ${decimalText(v.peakValue, v.decimals)}`;
    } else {
      text = beside && t.what === 'label' ? v.label || '' : labelWithUnit(v.label || '', v.unit || '');
      if (v.alert && v.alert.text) {
        text = v.alert.text;
        color = own || colors.digits;
      }
    }
    if (!text) continue;
    const size = Math.min(t.size, t.room / (text.length * 0.56));
    out.push(svg('text', {
      class: 'plate-text', x: f1(rect.x + t.x), y: f1(rect.y + t.baseline),
      style: `fill:${color};font-size:${f1(size)}px;font-weight:${t.what === 'number' ? 600 : 400};text-anchor:middle;dominant-baseline:alphabetic`,
    }, text));
  }
  return out;
}

// The dial for a value in `rect` (screen pixels). `style` "gauge" or "both" (digits in the
// dial); `look` its design (none: Classic); `theme` the theme colours; `scale` { min, max };
// `zones` from gaugeZones(); `value` where it points (default: a bit past the middle);
// `decimals` of the digits; `peak` "max" or "min": with its mark. For a design on a plate also `low`,
// `high` and `middle` (fractions of the scale), `fresh` (false: no value) and `alert` ({ style:
// "number" or "background", color, text }). Returns null when the rect is too small for the dial:
// the screen then shows the number.
export function gaugeSvg(rect, opts) {
  const {
    style, look = DEFAULT_LOOK, theme = {}, scale, zones = [], label = '', unit = '', value, decimals = 0, needle, peak = '',
  } = opts;
  const n = normalizeLook(look);
  const g = gaugeGeometry(rect.w, rect.h, style, n);
  if (!g.valid) return null;
  const c = lookColors(n, { ...theme, ...(needle && !theme.needle ? { needle } : {}) });
  if (hasPlate(n.design)) return svg('g', { class: 'gauge' }, plateParts(g, n, c, style, [opts], theme, rect));
  const shown = Number.isFinite(value) ? value : scale.min + (scale.max - scale.min) * 0.62;
  const id = `gclip${++clipSeq}`;
  const kids = [
    svg('defs', null, svg('clipPath', { id }, svg('rect', { x: rect.x, y: rect.y, width: rect.w, height: rect.h }))),
  ];
  const parts = [...shapesSvg(dialShapes(g, n, c, scale, zones), g, rect.x, rect.y, n.opacity)];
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
