// Draws an analog gauge in an SVG preview the way the dashboard draws it on the screen
// (src/display/widgets/value_widget_gauge.cpp): the shapes of model/gauge_design.js, in the
// geometry of model/gauge.js.

import { svg } from '../ui.js';
import { readableOn } from '../model/color.js';
import { designValues, gaugeFraction, gaugeGeometry, hasPlate } from '../model/gauge.js';
import {
  DEFAULT_LOOK, dialShapes, hasBand, lookColors, normalizeLook, partColor, peakShapes, valueShapes,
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

const SAMPLES = [0.62, 0.5, 0.68, 0.35, 0.55];  // where the values of a preview are
const STALE = '#424242';  // plate_gauge.cpp kStale
const decimalText = (v, decimals) => v.toFixed(Math.max(0, Math.min(6, decimals | 0)));

// A tint of a gradient as it can be seen on the `patch` of an alert, or else on the face of the dial
// (gradient.cpp visibleTint).
function visibleTint(tint, patch, c, n) {
  const behind = patch || (n.opacity.face >= 50 ? c.face : null);
  return tint && behind ? readableOn(tint, behind) : tint;
}

// A design on a plate, as PlateGauge (lib/dashcore plate_gauge.cpp) shows it. `values`: what
// gaugeSvg() takes for one value, for each of them.
function plateParts(g, n, c, style, values, theme, rect, empty) {
  const many = designValues(n.design) > 1;
  const shown = values.map((v, i) => {
    if (v.used === false) return v;
    const { min, max } = v.scale;
    const value = Number.isFinite(v.value) ? v.value : min + (max - min) * (v.sample ?? SAMPLES[i % SAMPLES.length]);
    const fraction = gaugeFraction(value, v.scale);
    const fresh = v.fresh !== false;
    const mark = v.cold ? gaugeFraction(v.cold.rpm, v.scale) : -1;
    const peak = !v.peak || !fresh ? -1 : Math.max(0, Math.min(1, fraction + (v.peak === 'max' ? 0.18 : -0.3)));
    const patch = v.alert?.style === 'background' ? v.alert.color : null;
    const own = v.alert?.style === 'number' ? v.alert.color : null;
    const tint = fresh && !own && v.tints ? v.tints(value) : {};  // of its gradient
    const seen = (color) => visibleTint(color, patch, c, n);
    return { ...v, value, fraction, fresh, patch, own, numberTint: seen(tint.number), meterTint: seen(tint.meter), peakAt: peak, peakValue: min + (max - min) * peak, mark };
  });
  // An alert's colour behind the value takes the plate; what lies on it can still be read. Behind one
  // of more values it is only its own part.
  const face = many ? null : shown[0].patch;
  const colors = { ...c };
  if (face) {
    for (const [role, color] of Object.entries(c)) if (color && role !== 'track') colors[role] = readableOn(color, face);
    colors.face = face;
  }
  const gauges = shown.map((v) => (v.used === false ? v : {
    scale: v.scale, zones: v.zones || [], ...placesOnScale(v.zones || [], v), fresh: v.fresh, fraction: v.fraction, peak: v.peakAt, mark: v.mark,
    color: v.own || v.meterTint || null, ...(many ? { fill: v.fill, patch: v.patch } : {}),
  }));
  const opacity = face ? { ...n.opacity, face: 100 } : n.opacity;
  const background = theme.background || '#000000';
  const moving = valueShapes(g, n, colors, gauges, null, { background }).filter((s) => colors.face || s.veil !== 'face');
  const out = [
    ...shapesSvg(dialShapes(g, n, colors, gauges), g, rect.x, rect.y, opacity),
    ...shapesSvg(moving, g, rect.x, rect.y, opacity),
  ];
  for (const t of plateTexts(g, n, style === 'both')) {
    const v = shown[t.value];
    if (!v || v.used === false) continue;
    const parts = plateText(t, v, c, face || v.patch).filter(([text]) => text);
    const letters = parts.reduce((sum, [text]) => sum + text.length, 0);
    if (!letters) continue;
    const size = Math.min(t.size, t.room / (letters * 0.56));
    out.push(svg('text', {
      class: 'plate-text', x: f1(rect.x + t.x), y: f1(rect.y + t.baseline),
      style: `font-size:${f1(size)}px;font-weight:${/label|name|line|numberUnit|peak|cold/i.test(t.what) ? 400 : 600};text-anchor:middle;dominant-baseline:alphabetic`,
    }, parts.map(([text, color]) => svg('tspan', { style: `fill:${color}` }, text))));
  }
  if (empty && shown.every((v) => v.used === false)) {
    out.push(boxText({ x: g.cx - g.r, y: g.cy - g.r * 0.1, w: 2 * g.r, h: g.r * 0.2 }, rect, empty, c.label || '#FFFFFF', { cls: 'plate-text', weight: 400 }));
  }
  return out;
}

// What a text of a plate says, in pieces [text, colour] (plate_gauge.cpp PlateGauge::texts). `v`: its
// value as plateParts() has it; `patch`: an alert's colour behind that.
function plateText(t, v, c, patch) {
  const unit = v.unit || '';
  const label = v.label || '';
  const beside = unitBesideNumber(unit);
  const behind = t.onPatch ? patch : null;
  const readable = (color) => (behind ? readableOn(color, behind) : color);
  const base = readable(t.own ? v.fill : c[t.color]);
  const number = v.fresh ? decimalText(v.value, v.decimals) : '--';
  const numberColor = v.fresh ? v.own || v.numberTint || base : readable(STALE);
  const alertText = v.alert?.text || '';
  const alertColor = v.own || (t.onPatch || !patch ? readable(c.digits || '#FFFFFF') : patch);
  const name = [alertText || (t.what === 'name' || (beside && t.what !== 'labelUnit') ? label : labelWithUnit(label, unit)), alertText ? alertColor : base];
  const peak = v.peakAt >= 0 ? `${v.peak} ${decimalText(v.peakValue, v.decimals)}` : '';
  switch (t.what) {
    case 'number': return [[number, numberColor], [beside && unit ? (unit === '°' ? unit : ` ${unit}`) : '', v.fresh && !v.own && !v.numberTint && c.unit ? readable(c.unit) : numberColor]];
    case 'plain': return [[number, numberColor]];
    case 'degrees': return [[number + (unit.startsWith('°') ? '°' : ''), numberColor]];
    case 'numberUnit': return [[number, numberColor], [` ${alertText || unit || label}`, alertText ? alertColor : base]];
    case 'line': return [[`${alertText || label} `, name[1]], [`${number}${unit && ` ${unit}`}`, numberColor]];
    case 'labelPeak': return [name, [alertText || !peak ? '' : ` ${peak}`, base]];
    case 'peak': return [[peak, base]];
    case 'coldValue': return [[v.cold ? v.cold.line : '', base]];
    case 'coldMax': return [v.cold && !alertText ? [`Cold, max ${v.cold.rpm}`, readable(c.low)] : name];
    default: return [name];
  }
}

// The dial for a value in `rect` (screen pixels). `style` "gauge" or "both" (digits in the
// dial); `look` its design (none: Classic); `theme` the theme colours; `scale` { min, max };
// `zones` from gaugeZones(); `value` where it points (default: a bit past the middle);
// `decimals` of the digits; `peak` "max" or "min": with its mark. For a design on a plate also `low`,
// `high` and `middle` (fractions of the scale), `fresh` (false: no value) and `alert` ({ style:
// "number" or "background", color, text }), and `cold` for Limit: { rpm, line } while the engine is cold.
// `tints(value)`: the colours of its gradient there, { number,
// meter }. A design with more than one value takes `values`: all of
// this for each of them, with its colour `fill`, or { used: false }; `empty`: what it says when none is used. Returns null when the rect is too small for the dial:
// the screen then shows the number.
export function gaugeSvg(rect, opts) {
  const {
    style, look = DEFAULT_LOOK, theme = {}, scale, zones = [], label = '', unit = '', value, decimals = 0, needle, peak = '',
  } = opts;
  const n = normalizeLook(look);
  const g = gaugeGeometry(rect.w, rect.h, style, n);
  if (!g.valid) return null;
  const c = lookColors(n, { ...theme, ...(needle && !theme.needle ? { needle } : {}) });
  if (hasPlate(n.design)) return svg('g', { class: 'gauge' }, plateParts(g, n, c, style, opts.values?.length ? opts.values : [{ fill: partColor(n.design, 0), ...opts }], theme, rect, opts.empty));
  const shown = Number.isFinite(value) ? value : scale.min + (scale.max - scale.min) * 0.62;
  const tints = opts.tints ? opts.tints(shown) : {};
  const tint = { number: visibleTint(tints.number, null, c, n), meter: visibleTint(tints.meter, null, c, n) };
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
      style: `fill:${tint.number || c.digits};font-size:${f1(size)}px;font-family:${family};font-weight:700;text-anchor:start;dominant-baseline:alphabetic`,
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
  const behind = { background: theme.background || '#000000', ...(tint.meter ? { alert: tint.meter } : {}) };
  const marks = peak ? peakShapes(g, n, c, Math.max(0, Math.min(1, fraction + (peak === 'max' ? 0.18 : -0.3))), behind) : [];
  const moving = valueShapes(g, n, c, zones, fraction, behind);
  parts.push(...shapesSvg(hasBand(n.design) ? [...moving, ...marks] : [...marks, ...moving], g, rect.x, rect.y));
  kids.push(svg('g', { 'clip-path': `url(#${id})` }, parts));
  return svg('g', { class: 'gauge' }, kids);
}
