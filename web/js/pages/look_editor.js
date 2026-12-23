// The look of a gauge: which of the designs, its colours and options, for a gauge of
// "Your own" (layout_editor.js). One of them can become the default look, which every gauge
// without a look of its own uses (also on the fixed layouts).
//  - designTiles(): the designs as small previews, to pick one (and "Number" when adding).
//  - lookPanel(): colour pickers and options of a look; the preview follows every pick at once.

import { h, segmented, svg, switchRow } from '../ui.js';
import { PANEL_IDS, designValues, hasPlate } from '../model/gauge.js';
import { gaugeSvg } from './gauge_svg.js';
import {
  ARCS, DESIGNS, THICKNESS, canLeaveOut, designRoles, hasArc, hasBand, hasNeedle, hasOpacity, hasTicks, lookColor, normalizeLook, storedLook,
} from '../model/gauge_design.js';

const TILE = 100;  // the previews are drawn on a 100 x 100 screen piece and scaled by CSS

// The picture of a tile: `kids` on the theme's background.
function tilePic(theme, ...kids) {
  return svg('svg', { class: 'design-pic', viewBox: `0 0 ${TILE} ${TILE}`, 'aria-hidden': 'true' },
    svg('rect', { x: 0, y: 0, width: TILE, height: TILE, rx: 12, fill: theme.background || '#000000' }), ...kids);
}

// A sample dial for the previews: `sample` { scale, zones, theme, label, unit, decimals }, and
// `values(design)`: those of a design with more than one, and `coldSample` for Limit (gaugeSvg()). Or a function that gives this for
// a design.
function dialPic(look, sampleOf, style) {
  const sample = typeof sampleOf === 'function' ? sampleOf(look.design) : sampleOf;
  const rect = { x: 0, y: 0, w: TILE, h: TILE };
  const values = designValues(look.design) > 1 && sample.values ? sample.values(look.design) : undefined;
  // Limit as it is while the engine is cold: without that it is a plain ring.
  return tilePic(sample.theme || {}, gaugeSvg(rect, { ...sample, style, look, values, cold: sample.coldSample }));
}

function numberPic(sample) {
  const theme = sample.theme || {};
  return tilePic(theme,
    svg('text', { x: TILE / 2, y: TILE * 0.47, style: `fill:${theme.value || '#FFFFFF'};font-size:34px;font-weight:700` }, '1234'),
    svg('text', { x: TILE / 2, y: TILE * 0.75, style: `fill:${theme.label || '#808080'};font-size:15px;font-weight:500` }, sample.label || ''));
}

// Buttons with a preview of each design, those with one value and those with more apart; `current` is a
// design id (or "number"). `number`: a "Number" choice in front. `onpick(id)`.
export function designTiles(current, sample, onpick, { number = false, style = 'both' } = {}) {
  const tile = (id, pic, label) => h('button', {
    type: 'button', class: `design-tile${current === id ? ' on' : ''}`, 'aria-pressed': String(current === id),
    'data-choice': id, onclick: () => onpick(id),
  }, pic, h('span', null, label));
  const tilesOf = (designs) => designs.map((d) => tile(d.value, dialPic({ design: d.value }, sample, style), d.label));
  const many = (d) => designValues(d.value) > 1;
  return h('div', { class: 'design-choice', role: 'group', 'aria-label': number ? 'Show as' : 'Design' },
    h('div', { class: 'design-tiles' }, number ? tile('number', numberPic(sample), 'Number') : null, tilesOf(DESIGNS.filter((d) => !many(d)))),
    h('div', { class: 'small muted' }, 'More values in one gauge'),
    h('div', { class: 'design-tiles' }, tilesOf(DESIGNS.filter(many))));
}

// The look with one colour changed (stored form).
function withColor(look, role, color) {
  const n = normalizeLook(look);
  return storedLook({ ...n, colors: { ...n.colors, [role]: color } }) || { design: 'classic' };
}

// The look with `role` hiding `percent` of what lies behind it; 0: the gauge does without it. `color`
// is what it has then.
function withOpacity(look, role, percent, color) {
  const n = normalizeLook(look);
  if (percent === 0) return withColor(n, role, 'none');
  return withColor({ ...n, opacity: { ...n.opacity, [role]: percent } }, role, color);
}

const opacityText = (percent) => (percent === 0 ? 'Gone' : (percent === 100 ? 'Full' : `${percent} %`));

function withOption(look, key, value) {
  return storedLook({ ...normalizeLook(look), [key]: value }) || { design: 'classic' };
}

// Colours and options of `look`. `theme`: the theme colours (Classic follows them).
// `onInput(look)`: a colour is being picked (update the previews only, keep this panel);
// `onChange(look)`: an edit is done. Both get the look as display.json stores it.
export function lookPanel(look, theme, { onInput, onChange }) {
  const n = normalizeLook(look);
  const rows = designRoles(n.design).map(({ role, label }) => {
    const cur = lookColor(n, role, theme);
    const input = h('input', {
      type: 'color', value: (cur || theme.background || '#000000').toLowerCase(), 'aria-label': label,
      oninput: () => onInput(withColor(n, role, input.value.toUpperCase())),
      onchange: () => onChange(withColor(n, role, input.value.toUpperCase())),
    });
    const own = !!n.colors[role];
    const name = h('span', { class: 'grow' }, label, own ? h('span', { class: 'own-mark', title: 'Changed from the design' }, ' •') : null);
    input.disabled = !cur;
    if (hasOpacity(n.design, role)) {
      // From gone, through half see-through (the page's background shows through it), to full.
      const amount = h('span', { class: 'amount' }, opacityText(cur ? n.opacity[role] : 0));
      const slider = h('input', {
        type: 'range', min: 0, max: 100, step: 5, value: String(cur ? n.opacity[role] : 0), 'aria-label': `${label}: how much it hides`,
        'data-look': `opacity-${role}`,
        oninput: () => {
          amount.textContent = opacityText(Number(slider.value));
          onInput(withOpacity(n, role, Number(slider.value), input.value.toUpperCase()));
        },
        onchange: () => onChange(withOpacity(n, role, Number(slider.value), input.value.toUpperCase())),
      });
      name.append(h('label', { class: 'row small see-through' }, slider, amount));
      return h('div', { class: 'row look-color' }, input, name);
    }
    if (canLeaveOut(n.design, role)) {
      const shown = h('input', {
        type: 'checkbox', checked: !!cur, 'aria-label': `${label}: shown`, 'data-look': `shown-${role}`,
        onchange: () => onChange(withColor(n, role, shown.checked ? input.value.toUpperCase() : 'none')),
      });
      name.append(h('label', { class: 'row small see-through' }, shown, 'Shown'));
      return h('div', { class: 'row look-color' }, input, name);
    }
    return h('label', { class: 'row look-color' }, input, name);
  });
  const opts = [];
  if (hasArc(n.design)) {
    opts.push(h('div', { class: 'field' }, h('span', null, 'Arc'),
      segmented(ARCS, n.arc, (v) => onChange(withOption(n, 'arc', v))),
      hasPlate(n.design) ? null
        : h('div', { class: 'small muted', style: { marginTop: '4px' } }, 'Auto: as round as the place allows, a half circle in a wide place.')));
  }
  if (hasTicks(n.design)) {
    opts.push(switchRow('Scale numbers', n.scaleNumbers, (on) => onChange(withOption(n, 'scaleNumbers', on))));
    opts.push(switchRow('Minor ticks', n.minorTicks, (on) => onChange(withOption(n, 'minorTicks', on))));
  }
  if (hasNeedle(n.design)) {
    opts.push(h('div', { class: 'field' }, h('span', null, hasPlate(n.design) ? 'Pointer' : 'Needle'), segmented(THICKNESS, n.needle, (v) => onChange(withOption(n, 'needle', v)))));
  }
  if (hasBand(n.design)) {
    opts.push(h('div', { class: 'field' }, h('span', null, n.design === 'graph' ? 'Thickness of the line' : 'Band thickness'),
      segmented(THICKNESS, n.band, (v) => onChange(withOption(n, 'band', v)))));
  }
  return h('div', { class: 'stack look-panel' },
    h('div', { class: 'look-colors' }, rows),
    h('p', { class: 'small muted' }, PANEL_IDS.includes(n.design) ? 'A dot marks a colour you changed.'
      : 'Alert zones on the scale keep the colours of their alert rules. A dot marks a colour you changed.'),
    ...opts);
}
