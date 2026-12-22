// The G-meter in the editor of a page of "Your own" (layout_editor.js): its picture, and its settings.

import { h, segmented, svg, switchRow } from '../ui.js';
import { G_METER, MAX_TRAIL, gMeterBall, gMeterDial, gMeterOptions, gMeterSample, gMeterTexts } from '../model/g_meter.js';
import { gaugeGeometry } from '../model/gauge.js';
import { lookColors, normalizeLook, storedPanelLook } from '../model/gauge_design.js';
import { lookPanel } from './look_editor.js';
import { f1, shapesSvg } from './shapes_svg.js';

const RANGES = [0.5, 1, 1.5, 2].map((g) => ({ value: g, label: `${g} g` }));

// The G-meter in `rect` with a sample of a drive; null when there is no room for it. `total`: how the
// value "G total" is shown, { unit, decimals }.
export function gMeterSvg(rect, item, theme, total = { unit: 'g', decimals: 2 }) {
  const o = gMeterOptions(item);
  const look = normalizeLook({ ...item.look, design: 'gmeter' });
  const g = gaugeGeometry(rect.w, rect.h, 'both', look);
  if (!g.valid) return null;
  const c = lookColors(look, theme);
  const now = gMeterSample(o);
  const at = gMeterTexts(g, o);
  const number = (v) => v.toFixed(Math.max(0, Math.min(6, total.decimals | 0)));
  const text = (place, weight, value) => {
    const size = Math.min(place.size, place.room / (value.length * 0.56));
    return svg('text', {
      class: 'plate-text', x: f1(rect.x + place.x), y: f1(rect.y + place.baseline),
      style: `fill:${c[place.color]};font-size:${f1(size)}px;font-weight:${weight};text-anchor:middle;dominant-baseline:alphabetic`,
    }, value);
  };
  return svg('g', { class: 'gauge' },
    shapesSvg(gMeterDial(g, c, o), g, rect.x, rect.y, look.opacity),
    shapesSvg(gMeterBall(g, c, now.way), g, rect.x, rect.y),
    text(at.total, 600, `${number(now.total)}${total.unit ? ` ${total.unit}` : ''}`),
    o.peaks ? ['up', 'right', 'down', 'left'].map((side) => text(at[side], 400, number(now[side]))) : null);
}

export const newGMeter = () => ({ type: 'gmeter', ...G_METER });

// Its settings. `edit(fn)`, `editFrom(fn)` and `live(fn)`: a change, one with a control that keeps the
// focus, and one while a colour is picked or a slider dragged; `details(content)`: a part that can be
// folded (layout_editor.js). `note`: what the motion sensor needs first, or ''.
export function gMeterParts(it, { edit, editFrom, live, theme, details, note }) {
  const seconds = () => (it.trail ? `Trail: ${it.trail} second${it.trail === 1 ? '' : 's'}` : 'Trail: none');
  const label = h('span', null, seconds());
  const trail = h('input', {
    type: 'range', min: 0, max: MAX_TRAIL, step: 1, value: String(it.trail), 'aria-label': 'Length of the trail', 'data-look': 'trail',
    oninput: () => {
      live(() => { it.trail = Number(trail.value); });
      label.textContent = seconds();
    },
    onchange: () => editFrom(() => { it.trail = Number(trail.value); }),
  });
  const setLook = (look) => {
    const own = storedPanelLook(look, 'gmeter');
    if (own) it.look = own;
    else delete it.look;
  };
  return [
    note ? h('div', { class: 'banner banner-warn', style: { margin: 0 } }, note) : null,
    h('div', { class: 'field' }, h('span', null, 'Outer circle'),
      segmented(RANGES, it.range, (v) => edit(() => { it.range = v; }), { label: 'Outer circle' }),
      h('div', { class: 'small muted', style: { marginTop: '4px' } }, 'A car on normal tyres reaches about 1 g.')),
    h('label', { class: 'field' }, label, trail),
    switchRow('Turn the direction around', it.flip, (on) => edit(() => { it.flip = on; }),
      'Off: the ball goes where you are pushed to: up when braking, left in a right-hand bend. On: where the car is pushed to.'),
    switchRow('Most in each direction', it.peaks, (on) => edit(() => { it.peaks = on; }),
      'Around the circle. A click on the knob, or two taps on the screen, starts them again.'),
    details(lookPanel({ ...it.look, design: 'gmeter' }, theme, { onInput: (look) => live(() => setLook(look)), onChange: (look) => editFrom(() => setLook(look)) })),
  ];
}
