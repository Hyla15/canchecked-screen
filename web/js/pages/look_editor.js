// The look of a gauge: which of the five designs, its colours and options, for a gauge of
// "Your own" (layout_editor.js). One of them can become the default look, which every gauge
// without a look of its own uses (also on the fixed layouts).
//  - designTiles(): the designs as small previews, to pick one (and "Number" when adding).
//  - lookPanel(): colour pickers and options of a look; the preview follows every pick at once.

import { h, segmented, svg, switchRow } from '../ui.js';
import { gaugeSvg } from './gauge_svg.js';
import {
  ARCS, DESIGNS, THICKNESS, designRoles, hasBand, hasNeedle, lookColor, normalizeLook, storedLook,
} from '../model/gauge_design.js';

const TILE = 100;  // the previews are drawn on a 100 x 100 screen piece and scaled by CSS

// A sample dial for the previews: `sample` { scale, zones, theme, label, unit, decimals }.
function tileSvg(look, sample, style = 'both') {
  const theme = sample.theme || {};
  const rect = { x: 0, y: 0, w: TILE, h: TILE };
  const dial = gaugeSvg(rect, { ...sample, style, look, value: sample.scale.min + (sample.scale.max - sample.scale.min) * 0.62 });
  return svg('svg', { class: 'design-pic', viewBox: `0 0 ${TILE} ${TILE}`, 'aria-hidden': 'true' },
    svg('rect', { x: 0, y: 0, width: TILE, height: TILE, rx: 12, fill: theme.background || '#000000' }), dial);
}

function numberSvg(sample) {
  const theme = sample.theme || {};
  return svg('svg', { class: 'design-pic', viewBox: `0 0 ${TILE} ${TILE}`, 'aria-hidden': 'true' },
    svg('rect', { x: 0, y: 0, width: TILE, height: TILE, rx: 12, fill: theme.background || '#000000' }),
    svg('text', { x: TILE / 2, y: TILE * 0.47, style: `fill:${theme.value || '#FFFFFF'};font-size:34px;font-weight:700` }, '1234'),
    svg('text', { x: TILE / 2, y: TILE * 0.75, style: `fill:${theme.label || '#808080'};font-size:15px;font-weight:500` }, sample.label || ''));
}

// Buttons with a preview of each design; `current` is a design id (or "number"). `number`: a
// "Number" choice in front. `onpick(id)`.
export function designTiles(current, sample, onpick, { number = false, style = 'both' } = {}) {
  const tiles = [];
  if (number) {
    tiles.push(h('button', {
      type: 'button', class: `design-tile${current === 'number' ? ' on' : ''}`, 'aria-pressed': String(current === 'number'),
      'data-choice': 'number', onclick: () => onpick('number'),
    }, numberSvg(sample), h('span', null, 'Number')));
  }
  for (const d of DESIGNS) {
    tiles.push(h('button', {
      type: 'button', class: `design-tile${current === d.value ? ' on' : ''}`, 'aria-pressed': String(current === d.value),
      'data-choice': d.value, onclick: () => onpick(d.value),
    }, tileSvg({ design: d.value }, sample, style), h('span', null, d.label)));
  }
  return h('div', { class: 'design-tiles', role: 'group', 'aria-label': number ? 'Show as' : 'Design' }, tiles);
}

// The look with one colour changed (stored form).
function withColor(look, role, color) {
  const n = normalizeLook(look);
  return storedLook({ ...n, colors: { ...n.colors, [role]: color } }) || { design: 'classic' };
}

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
    if (role === 'face') {
      // The dial may be see-through: the page's background shows through it.
      const see = h('input', {
        type: 'checkbox', checked: !cur, 'aria-label': 'See-through dial',
        onchange: () => onChange(withColor(n, role, see.checked ? 'none' : input.value.toUpperCase())),
      });
      input.disabled = !cur;
      name.append(h('label', { class: 'row small see-through' }, see, 'See-through'));
      return h('div', { class: 'row look-color' }, input, name);
    }
    return h('label', { class: 'row look-color' }, input, name);
  });
  const opts = [
    h('div', { class: 'field' }, h('span', null, 'Arc'),
      segmented(ARCS, n.arc, (v) => onChange(withOption(n, 'arc', v))),
      h('div', { class: 'small muted', style: { marginTop: '4px' } }, 'Auto: as round as the place allows, a half circle in a wide place.')),
    switchRow('Scale numbers', n.scaleNumbers, (on) => onChange(withOption(n, 'scaleNumbers', on))),
    switchRow('Minor ticks', n.minorTicks, (on) => onChange(withOption(n, 'minorTicks', on))),
  ];
  if (hasNeedle(n.design)) {
    opts.push(h('div', { class: 'field' }, h('span', null, 'Needle'), segmented(THICKNESS, n.needle, (v) => onChange(withOption(n, 'needle', v)))));
  }
  if (hasBand(n.design)) {
    opts.push(h('div', { class: 'field' }, h('span', null, 'Band thickness'),
      segmented(THICKNESS, n.band, (v) => onChange(withOption(n, 'band', v)))));
  }
  return h('div', { class: 'stack look-panel' },
    h('div', { class: 'look-colors' }, rows),
    h('p', { class: 'small muted' }, 'Alert zones on the scale keep the colours of their alert rules. A dot marks a colour you changed.'),
    ...opts);
}

// The look with only its design kept (the design's own colours and options).
export const designDefaults = (look) => ({ design: normalizeLook(look).design });
