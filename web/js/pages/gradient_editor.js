// The colour gradient of a value (its row in the Display tab's "Values and alerts" card): on or off, what has
// the colours, and two to four points, each a value with a colour. The rules are in model/gradient.js.

import { GRADIENT_ON, MAX_POINTS, MIN_POINTS, newGradient, normalizeGradient, withPoint } from '../model/gradient.js';
import { ownNumber, shownNumber } from '../profile/units.js';
import { field, h, segmented, switchRow } from '../ui.js';

// `gradient`: display.json's, or none; `unit`: the unit that the value is shown in, when it is not its
// own, and `text` what that is called; `scale`: of its gauges, in its own unit. `onChange(g, live)`:
// null for no gradient; live: a colour is being picked, so this must not be drawn again.
export function gradientEditor({ gradient, unit, text, scale, onChange }) {
  const g = normalizeGradient(gradient);
  const parts = [switchRow('Colour gradient', !!g, (on) => onChange(on ? newGradient(scale) : null),
    'The colour goes along with the value, with tints between the points. An alert\'s colour comes first.')];
  if (!g) return h('div', { class: 'stack', 'data-keep': 'gradient' }, parts);

  const { points } = g;
  const first = points[0].at;
  const range = points[points.length - 1].at - first;
  const bar = h('div', { class: 'gradient-bar', 'aria-hidden': 'true' });
  const paint = (colors) => {
    bar.style.background = `linear-gradient(90deg, ${colors.map((c, i) => `${c} ${Math.round(((points[i].at - first) / range) * 100)}%`).join(', ')})`;
  };
  paint(points.map((p) => p.color));
  const withChange = (i, change) => ({ ...g, points: points.map((p, k) => (k === i ? { ...p, ...change } : p)) });
  const rows = points.map((p, i) => {
    const own = String(shownNumber(unit, p.at));
    const at = h('input', {
      type: 'number', inputMode: 'decimal', step: 'any', value: own, 'aria-label': `Point ${i + 1}: value`,
      onchange: () => {
        const v = Number(at.value);
        // Two points at one value would leave one of them out.
        const next = at.value !== '' && Number.isFinite(v) ? normalizeGradient(withChange(i, { at: ownNumber(unit, v) })) : null;
        if (next && next.points.length === points.length) onChange(next, false);
        else at.value = own;
      },
    });
    const color = h('input', {
      type: 'color', value: p.color.toLowerCase(), 'aria-label': `Point ${i + 1}: colour`,
      oninput: () => {
        paint(points.map((x, k) => (k === i ? color.value : x.color)));
        onChange(withChange(i, { color: color.value.toUpperCase() }), true);
      },
      onchange: () => onChange(withChange(i, { color: color.value.toUpperCase() }), false),
    });
    return h('div', { class: 'row gradient-point' }, color, at, text ? h('span', { class: 'muted' }, text) : null,
      h('button', {
        class: 'small icon', 'aria-label': `Remove point ${i + 1}`, disabled: points.length <= MIN_POINTS,
        onclick: () => onChange({ ...g, points: points.filter((_, k) => k !== i) }, false),
      }, '✕'));
  });
  parts.push(field('What gets the colour', segmented(GRADIENT_ON, g.on || 'both', (on) => onChange(normalizeGradient({ ...g, on }), false))),
    h('div', { class: 'small muted' }, 'The meter is the needle, arc, blocks or bar.'),
    bar, ...rows,
    h('div', { class: 'row' }, h('button', { class: 'small', disabled: points.length >= MAX_POINTS, onclick: () => onChange(withPoint(g), false) }, '+ Add point')));
  return h('div', { class: 'stack', 'data-keep': 'gradient' }, parts);
}
