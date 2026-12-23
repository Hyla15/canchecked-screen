// A graph in the editor of a page of "Your own" (layout_editor.js): its picture, and its settings.

import { field, fmtValue, h, segmented, svg } from '../ui.js';
import { lookColors, normalizeLook, storedPanelLook } from '../model/gauge_design.js';
import { GRAPH, GRAPH_SECONDS, graphDial, graphHelp, graphOptions, graphPlace, graphSample } from '../model/graph.js';
import { lookPanel } from './look_editor.js';
import { f1, shapesSvg } from './shapes_svg.js';

// The graph in `rect`; null when there is no room for it. `d`: how the value is shown { label, unit,
// decimals }, `gauge`: the scale of its gauges, `shown(v)`: a number of its own unit in the one that is shown.
export function graphSvg(rect, item, theme, d, gauge, shown = (v) => v) {
  const own = graphOptions(item);
  const o = { ...own };
  for (const k of ['min', 'max', 'helpAt']) if (k in own) o[k] = shown(own[k]);
  const look = normalizeLook({ ...item.look, design: 'graph' });
  const g = graphPlace(rect.w, rect.h, o, look);
  if (!g) return null;
  const c = lookColors(look, theme);
  const now = graphSample(o, gauge);
  const beside = [...(d.unit || '')].length <= 2;  // dash::unitBesideNumber
  const text = (place, weight, value) => {
    const size = Math.min(place.size, place.room / (value.length * 0.56));
    return svg('text', {
      class: 'plate-text', x: f1(rect.x + place.x), y: f1(rect.y + place.baseline),
      style: `fill:${c[place.color]};font-size:${f1(size)}px;font-weight:${weight};text-anchor:middle;dominant-baseline:alphabetic`,
    }, value);
  };
  const points = now.line.map((v, i) => `${f1(rect.x + g.plot.x + (g.plot.w * i) / (now.line.length - 1))},${f1(rect.y + g.plot.y + (1 - v) * g.plot.h)}`);
  return svg('g', { class: 'gauge' },
    shapesSvg(graphDial(g, c), g.plate, rect.x, rect.y, look.opacity),
    shapesSvg(graphHelp(g, c, now.help), g.plate, rect.x, rect.y),
    svg('polyline', { class: 'graph-line', points: points.join(' '), fill: 'none', stroke: c.fill, 'stroke-width': f1(2 * g.half), 'stroke-linejoin': 'round' }),
    text(g.number, 600, `${fmtValue(now.number, d.decimals)}${beside && d.unit ? ` ${d.unit}` : ''}`),
    text(g.label, 400, `${d.label}${beside || !d.unit ? '' : ` ${d.unit}`}, ${o.seconds} s`));
}

export const newGraph = (key) => ({ type: 'graph', key, ...GRAPH });

// Its settings. `edit(fn)`, `editFrom(fn)`, `live(fn)`, `details(content)`: as for the G-meter
// (item_gmeter.js). `value`: the field to choose its value with; `unit`: { text, shown(v), own(v) } of that
// value; `others`: the values that the dashed line can follow, { key, label }; `setWide(on)`: the other plate.
export function graphParts(it, { edit, editFrom, live, theme, details, value, unit, others, setWide }) {
  const seconds = () => `Time: ${it.seconds} seconds`;
  const label = h('span', null, seconds());
  const time = h('input', {
    type: 'range', ...GRAPH_SECONDS, step: 5, value: String(it.seconds), 'aria-label': 'Time', 'data-look': 'seconds',
    oninput: () => {
      live(() => { it.seconds = Number(time.value); });
      label.textContent = seconds();
    },
    onchange: () => editFrom(() => { it.seconds = Number(time.value); }),
  });
  const withUnit = (text) => (unit.text ? `${text} (${unit.text})` : text);
  // A number in the unit that is shown; `empty` when it may be left out.
  const number = (k, title, empty) => {
    const was = Number.isFinite(it[k]) ? String(unit.shown(it[k])) : '';
    const input = h('input', {
      type: 'number', inputMode: 'decimal', step: 'any', value: was, placeholder: empty || '', 'aria-label': title,
      onchange: () => {
        const v = Number(input.value);
        const next = { ...it, [k]: input.value === '' ? undefined : unit.own(v) };
        if ((input.value === '' && !empty) || !Number.isFinite(v) || next.min >= next.max) input.value = was;
        else edit(() => { if (input.value === '') delete it[k]; else it[k] = unit.own(v); });
      },
    });
    return field(withUnit(title), input);
  };
  const help = Number.isFinite(it.helpAt) ? 'number' : (it.helpKey ? 'value' : 'none');
  const setHelp = (kind) => edit(() => {
    delete it.helpAt;
    delete it.helpKey;
    if (kind === 'number') it.helpAt = unit.middle;
    if (kind === 'value') it.helpKey = others[0].key;
  });
  const kinds = [{ value: 'none', label: 'None' }, { value: 'number', label: 'A number' }];
  if (others.length || help === 'value') kinds.push({ value: 'value', label: 'A value' });
  const other = h('select', { 'aria-label': 'Value of the dashed line', onchange: () => edit(() => { it.helpKey = other.value; }) },
    others.map((o) => h('option', { value: o.key, selected: o.key === it.helpKey }, o.label)),
    help !== 'value' || others.some((o) => o.key === it.helpKey) ? null : h('option', { value: it.helpKey, selected: true }, it.helpKey));
  const setLook = (look) => {
    const own = storedPanelLook(look, 'graph');
    if (own) it.look = own;
    else delete it.look;
  };
  return [
    value,
    h('div', { class: 'field' }, h('span', null, 'Plate'),
      segmented([{ value: false, label: 'Round' }, { value: true, label: 'Rectangle' }], it.wide, setWide, { label: 'Plate' })),
    h('label', { class: 'field' }, label, time),
    h('div', { class: 'grid2' }, number('min', 'Scale from', 'automatic'), number('max', 'Scale to', 'automatic')),
    h('p', { class: 'small muted', style: { margin: 0 } }, 'Automatic: around what the line does. It goes on while another page is on the screen.'),
    h('div', { class: 'field' }, h('span', null, 'Dashed line'), segmented(kinds, help, setHelp, { label: 'Dashed line' })),
    help === 'number' ? number('helpAt', 'Dashed line at') : null,
    help === 'value' ? field('At what this is now', other) : null,
    details(lookPanel({ ...it.look, design: 'graph' }, theme, { onInput: (look) => live(() => setLook(look)), onChange: (look) => editFrom(() => setLook(look)) })),
  ];
}
