// A correction map in the editor of a page of "Your own" (layout_editor.js): its picture, and its settings.
// The whole map with all its numbers is on the Logs tab (maps_card.js).

import { field, fmtValue, focusOn, h, modal, replace, segmented, svg, switchRow } from '../ui.js';
import { textColorOn } from '../model/color.js';
import { MAP_CELLS, MAP_POINTS, MAP_SPAN, MOST_STAY_MS, STOICH_PETROL, cellText, defaultPoints, evenPoints, mapOptions, mapRange, mixtureUnit, validPoints } from '../model/correction_map.js';
import { lookColors, normalizeLook, storedPanelLook } from '../model/gauge_design.js';
import { graphDial } from '../model/graph.js';
import { cellTone, mapColor, mapPanelPlace, pointText, sampleMap } from '../model/map_panel.js';
import { lookPanel } from './look_editor.js';
import { f1, shapesSvg } from './shapes_svg.js';

const CAPITAL = 0.72;  // the height of a digit, in its size
const DIGIT = 0.56;

// The map in `rect` with the readings of a sample; null when there is no room for it. `shownOf(key)`: how a
// value is shown { label, unit, decimals, shown(v) }.
export function mapSvg(rect, item, theme, shownOf) {
  const o = mapOptions(item);
  const look = normalizeLook({ ...item.look, design: 'map' });
  const columns = Math.min(o.across.points.length, o.cells);
  const rows = Math.min(o.up.points.length, o.cells);
  const g = mapPanelPlace(rect.w, rect.h, o, columns, rows);
  if (!g) return null;
  const c = lookColors(look, theme);
  const [across, up, measured] = [o.across.key, o.up.key, o.measured].map(shownOf);
  const unit = mixtureUnit(measured.ownUnit, o.measured);
  const good = o.goodAt ?? (unit === 'lambda' ? 1 : STOICH_PETROL);
  const now = sampleMap(columns, rows, good);
  const text = (x, y, size, room, value, color, weight = 400, anchor = 'middle', longest = value.length) => svg('text', {
    class: 'plate-text', x: f1(rect.x + x), y: f1(rect.y + y),
    style: `fill:${color};font-size:${f1(Math.min(size, room / (longest * DIGIT)))}px;font-weight:${weight};text-anchor:${anchor};dominant-baseline:alphabetic`,
  }, value);
  const at = Math.floor(now.y + 0.5) * columns + Math.floor(now.x + 0.5);
  const cells = now.cells.map((cell, i) => {
    const x = g.grid.x + (i % columns) * g.cellW;
    const y = g.grid.y + (rows - 1 - Math.floor(i / columns)) * g.cellH;
    const tone = cellTone(cell, o, unit);
    const color = tone ? mapColor(c, theme.background || '#000000', tone) : c.track;
    const box = (more) => svg('rect', { x: f1(rect.x + x), y: f1(rect.y + y), width: g.cellW - g.gap, height: g.cellH - g.gap, ...more });
    return [
      color ? box({ class: 'map-cell', fill: color }) : null,
      g.cellSize && cell.count && !(i === at && o.bigNumber)
        ? text(x + (g.cellW - g.gap) / 2, y + (g.cellH - g.gap) / 2 + g.cellSize * CAPITAL / 2, g.cellSize, g.cellW - g.gap, cellText(cell, o.shows, measured.decimals), color ? textColorOn(color) : c.label, 600)
        : null,
      i === at ? svg('rect', { x: f1(rect.x + x + g.gap / 2), y: f1(rect.y + y + g.gap / 2), width: g.cellW - 2 * g.gap, height: g.cellH - 2 * g.gap, fill: 'none', stroke: c.needle, 'stroke-width': g.gap }) : null,
    ];
  });
  // Around the middle of the points, as with a drive.
  const from = (points, size) => Math.floor((points.length - size) / 2);
  const point = (axis, i, size, d) => pointText(d.shown(axis.points[from(axis.points, size) + i]));
  const axes = [];
  const longest = Math.max(...o.across.points.map((v) => pointText(across.shown(v)).length));  // all the same size, as on the screen
  for (let i = columns - 1; i >= 0; i -= g.everyColumn) {
    axes.push(text(g.grid.x + (i + 0.5) * g.cellW, g.grid.y + g.grid.h + g.axisSize, g.axisSize, g.cellW * g.everyColumn * 0.88, point(o.across, i, columns, across), c.numbers, 400, 'middle', longest));
  }
  for (let i = rows - 1; i >= 0; i -= g.everyRow) {
    axes.push(text(g.grid.x - g.axisSize * 0.35, g.grid.y + g.grid.h - (i + 0.5) * g.cellH + g.axisSize * CAPITAL / 2, g.axisSize, g.grid.x, point(o.up, i, rows, up), c.numbers, 400, 'end'));
  }
  const withUnit = (d) => (d.unit ? `${d.label} ${d.unit}` : d.label);
  const before = { factor: '', percent: '%, ', measured: `${measured.label}, ` }[o.shows];
  return svg('g', { class: 'gauge' },
    shapesSvg(graphDial(g, c), g.plate, rect.x, rect.y, look.opacity), cells.flat(), axes,
    svg('circle', {
      cx: f1(rect.x + g.grid.x + (now.x + 0.5) * g.cellW), cy: f1(rect.y + g.grid.y + g.grid.h - (now.y + 0.5) * g.cellH), r: f1(g.dot),
      fill: g.cellSize && !o.bigNumber ? 'none' : c.needle, stroke: g.cellSize && !o.bigNumber ? c.needle : textColorOn(c.needle), 'stroke-width': f1(Math.max(1, g.dot * 0.22)),
    }),
    g.number ? text(g.number.x, g.number.baseline, g.number.size, g.number.room, `${cellText(now.cells[at], o.shows, measured.decimals)}${o.shows === 'percent' ? ' %' : ''}`, c.digits, 600) : null,
    text(g.label.x, g.label.baseline, g.label.size, g.label.room, `${before}${withUnit(up)} / ${withUnit(across)}`, c.label));
}

// Asks for the points of an axis: how many, and each of them, in the unit that is shown. Resolves to
// them in the value's own unit, or null.
export function askPoints(title, points, unit) {
  return modal(title, null, (done) => {
    let list = points.map((p) => String(Number(unit.shown(p).toFixed(3))));
    const grid = h('div', { class: 'map-points' });
    const wrong = h('p', { class: 'small', style: { color: 'var(--danger)' }, hidden: true });
    const numbers = () => list.map((t) => (t.trim() === '' ? NaN : Number(t.replace(',', '.'))));
    const draw = () => replace(grid, list.map((t, i) => {
      const input = h('input', {
        type: 'text', inputMode: 'decimal', autocomplete: 'off', value: t, 'aria-label': `Point ${i + 1}`,
        oninput: () => { list[i] = input.value; wrong.hidden = true; },
      });
      return input;
    }));
    const count = h('select', {
      'aria-label': 'How many',
      onchange: () => {
        const n = Number(count.value);
        const now = numbers();
        // One more goes on as the last two did; the ones that go are the highest.
        while (list.length < n) {
          const [a, b] = numbers().slice(-2);
          list.push(Number.isFinite(a) && Number.isFinite(b) ? String(Number((b + (b - a)).toFixed(3))) : '');
        }
        if (n < now.length) list = list.slice(0, n);
        wrong.hidden = true;
        draw();
      },
    }, Array.from({ length: MAP_POINTS.max - MAP_POINTS.min + 1 }, (_, i) => MAP_POINTS.min + i)
      .map((n) => h('option', { value: String(n), selected: n === list.length }, `${n} points`)));
    const say = (text) => {
      wrong.textContent = text;
      wrong.hidden = false;
    };
    const spread = () => {
      const now = numbers();
      const [from, to] = [now[0], now[now.length - 1]];
      if (!(from < to)) return say('Fill in the first and the last point; the last one is the highest.');
      list = evenPoints(from, to, list.length).map(String);
      wrong.hidden = true;
      return draw();
    };
    const save = () => {
      const now = numbers();
      const own = now.map((v) => unit.own(v));
      if (now.some((v) => !Number.isFinite(v))) return say('Every point needs a number.');
      return validPoints(own) ? done(own) : say('Every point has to be higher than the one before it.');
    };
    draw();
    return {
      body: [
        field('How many', count),
        h('p', { class: 'small muted' }, `From low to high${unit.text ? `, in ${unit.text}` : ''}. They do not have to be as far apart. The same points as the table in your ECU make it easy to copy the corrections.`),
        grid,
        h('div', { class: 'row' }, h('button', { class: 'small', onclick: spread }, 'Spread evenly from the first to the last')),
        wrong,
        h('div', { class: 'row' },
          h('button', { onclick: () => done(null) }, 'Cancel'),
          h('button', { class: 'primary', onclick: save }, 'Use these')),
      ],
      focus: () => focusOn(grid.querySelector('input')),
    };
  });
}

const FORMS = [
  { value: 'off', label: 'Off' }, { value: 'percent0', label: '% around 0' }, { value: 'percent100', label: '% around 100' }, { value: 'factor', label: 'Factor around 1' },
];
const FORM_HINT = {
  off: 'Some ECUs correct the mixture themselves while you drive. Choose the form that yours sends, or leave this off: then it does not count.',
  percent0: '+5 means that the ECU adds 5 % fuel; 0 is no correction.', percent100: '105 means that the ECU adds 5 % fuel; 100 is no correction.',
  factor: '1.05 means that the ECU adds 5 % fuel; 1 is no correction.',
};

// Its settings. `edit(fn)`, `editFrom(fn)`, `live(fn)`: as for the G-meter (item_gmeter.js); `fold(id, title, content)`:
// a part that can be closed; `choices(now)`: the values it can look at, { key, label }, and `now` when that is not one of
// them; `unitOf(key)`: { text, shown(v), own(v) }; `ownUnit(key)`: what the value is in itself; `notes`: what mapNotes()
// says; `setWide(on)`: the other plate; `whole()`: shows the whole map.
export function mapParts(it, { edit, editFrom, live, theme, fold, choices, unitOf, ownUnit, notes, setWide, whole }) {
  const select = (title, now, onpick, none) => {
    const sel = h('select', { 'aria-label': title, onchange: () => edit(() => onpick(sel.value)) },
      none || !now ? h('option', { value: '', selected: !now }, none || '(choose a value)') : null,
      choices(now).map((o) => h('option', { value: o.key, selected: o.key === now }, o.label)));
    return sel;
  };
  // A number, in the unit of `key` when that is given; `empty`: the text of one that may be left out.
  const number = (title, now, onset, { key, empty, min = -Infinity, max = Infinity } = {}) => {
    const unit = key ? unitOf(key) : { text: '', shown: (v) => v, own: (v) => v };
    const was = Number.isFinite(now) ? String(unit.shown(now)) : '';
    const input = h('input', {
      type: 'number', inputMode: 'decimal', step: 'any', value: was, placeholder: empty || '', 'aria-label': title,
      onchange: () => {
        const v = unit.own(Number(input.value));
        const none = input.value === '';
        if (none ? !empty : !Number.isFinite(v) || v < min || v > max || onset(v, true) === false) input.value = was;
        else edit(() => onset(none ? undefined : v));
      },
    });
    return field(unit.text ? `${title} (${unit.text})` : title, input);
  };
  const put = (k) => (v, check) => {
    if (check) return true;
    if (v === undefined) delete it[k];
    else it[k] = v;
    return true;
  };
  const axis = (k, title) => {
    const a = it[k];
    const unit = unitOf(a.key);
    const d = (v) => pointText(unit.shown(v));
    return h('div', { class: 'stack' },
      field(title, select(title, a.key, (key) => { it[k] = { key, points: defaultPoints(key) }; })),
      h('div', { class: 'row between' },
        h('span', { class: 'small muted' }, `${a.points.length} points, ${d(a.points[0])} to ${d(a.points[a.points.length - 1])}${unit.text ? ` ${unit.text}` : ''}`),
        h('button', {
          class: 'small',
          onclick: async () => {
            const points = await askPoints(`Points ${title.toLowerCase()}`, a.points, unit);
            if (points) edit(() => { it[k] = { key: a.key, points }; });
          },
        }, 'Change…')));
  };
  const fixed = Number.isFinite(it.targetAt);
  const unit = mixtureUnit(ownUnit(it.measured), it.measured);
  const range = mapRange({}, unit);
  const setLook = (look) => {
    const own = storedPanelLook(look, 'map');
    if (own) it.look = own;
    else delete it.look;
  };
  const span = () => `Colours: all rich or all lean at ${it.span} % off`;
  const spanLabel = h('span', null, span());
  const spanSlider = h('input', {
    type: 'range', ...MAP_SPAN, step: 1, value: String(it.span), 'aria-label': 'How far off is all rich or all lean', 'data-look': 'span',
    oninput: () => {
      live(() => { it.span = Number(spanSlider.value); });
      spanLabel.textContent = span();
    },
    onchange: () => editFrom(() => { it.span = Number(spanSlider.value); }),
  });
  const cells = h('select', { 'aria-label': 'Cells on the screen', onchange: () => edit(() => { it.cells = Number(cells.value); }) },
    MAP_CELLS.map((n) => h('option', { value: String(n), selected: n === it.cells }, `${n} x ${n}`)));
  return [
    ...notes.map((n) => h('p', { class: `small ${n.bad ? 'warn-text' : 'muted'}`, style: { margin: 0 } }, n.text)),
    h('div', { class: 'field' }, h('span', null, 'The cells show'),
      segmented([{ value: 'factor', label: '1.05' }, { value: 'percent', label: '+5 %' }, { value: 'measured', label: 'Measured' }], it.shows, (v) => edit(() => { it.shows = v; }), { label: 'The cells show' }),
      h('div', { class: 'small muted', style: { marginTop: '4px' } }, it.shows === 'measured' ? 'The measured mixture, on average.'
        : 'The correction: what was measured divided by what was wanted. Above 1 (or 0 %) it was lean and needs more fuel. Another choice here, or fewer cells, never clears what was collected.')),
    field('Cells on the screen', cells, 'With fewer than the map has, the screen shows the part around the dot and moves along with it.'),
    h('div', { class: 'field' }, h('span', null, 'Numbers in the cells'),
      segmented([{ value: 'auto', label: 'Automatic' }, { value: 'on', label: 'On' }, { value: 'off', label: 'Off' }], it.numbers, (v) => edit(() => { it.numbers = v; }), { label: 'Numbers in the cells' }),
      h('div', { class: 'small muted', style: { marginTop: '4px' } }, 'Automatic: only where they are large enough to read.')),
    switchRow('Big number', it.bigNumber, (on) => edit(() => { it.bigNumber = on; }), 'That of the cell with the dot.'),
    h('div', { class: 'field' }, h('span', null, 'Plate'),
      segmented([{ value: false, label: 'Round' }, { value: true, label: 'Rectangle' }], it.wide, setWide, { label: 'Plate' })),
    fold('map', 'What it measures', h('div', { class: 'stack' },
      h('p', { class: 'small muted', style: { margin: 0 } }, 'Something else here is another map: it starts empty. Values come from the CAN data and the value list below; one that is off there works here.'),
      axis('across', 'From left to right'), axis('up', 'From the bottom to the top'),
      field('Measured mixture', select('Measured mixture', it.measured, (key) => {
        it.measured = key;
        delete it.low;  // those of the one before
        delete it.high;
      })),
      h('div', { class: 'field' }, h('span', null, 'Wanted mixture'),
        segmented([{ value: false, label: 'A value' }, { value: true, label: 'A number' }], fixed, (on) => edit(() => {
          if (on) it.targetAt = unit === 'lambda' ? 1 : STOICH_PETROL;
          else delete it.targetAt;
        }), { label: 'Wanted mixture' })),
      fixed ? number('Wanted', it.targetAt, put('targetAt'), { min: 0.01, max: 100 })
        : field('From', select('Wanted mixture from', it.target, (key) => { it.target = key; }, '(nothing)')),
      h('div', { class: 'field' }, h('span', null, 'Lambda correction of the ECU'),
        segmented(FORMS, it.trimForm, (v) => edit(() => { it.trimForm = v; }), { wrap: true, label: 'Form of the lambda correction' }),
        h('div', { class: 'small muted', style: { marginTop: '4px' } }, FORM_HINT[it.trimForm])),
      field('Its value', select('Value of the lambda correction', it.trim || '', (key) => { if (key) it.trim = key; else delete it.trim; }, '(nothing)')))),
    fold('rules', 'When a reading counts', h('div', { class: 'stack' },
      number('Seconds in the same cell', it.stayMs / 1000, (v, check) => {
        if (!check) it.stayMs = Math.round(v * 1000);
        return true;
      }, { min: 0, max: MOST_STAY_MS / 1000 }),
      h('div', { class: 'grid2' },
        number('Mixture above', it.low, (v, check) => (check ? v < (it.high ?? range.high) : put('low')(v)), { empty: String(range.low) }),
        number('Mixture below', it.high, (v, check) => (check ? v > (it.low ?? range.low) : put('high')(v)), { empty: String(range.high) })),
      h('p', { class: 'small muted', style: { margin: 0 } }, 'Off the throttle, and at the ends of what the sensor can measure, the mixture says nothing: that falls outside this range.'),
      switchRow('Only with a warm engine', it.warm, (on) => edit(() => { it.warm = on; }), 'A temperature that is not there does not stop anything.'),
      it.warm ? field('Temperature', select('Temperature of a warm engine', it.warmKey, (key) => { it.warmKey = key; }, '(nothing)')) : null,
      it.warm ? number('Warm from', it.warmFrom, put('warmFrom'), { key: it.warmKey }) : null)),
    fold('look', 'Colours', h('div', { class: 'stack' },
      h('label', { class: 'field' }, spanLabel, spanSlider),
      it.shows === 'measured' ? number('Good without a wanted mixture', it.goodAt, put('goodAt'), { empty: fmtValue(unit === 'lambda' ? 1 : STOICH_PETROL, 1), min: 0.01, max: 100 }) : null,
      lookPanel({ ...it.look, design: 'map' }, theme, { onInput: (look) => live(() => setLook(look)), onChange: (look) => editFrom(() => setLook(look)) }))),
    h('div', { class: 'row' }, h('button', { class: 'small', onclick: whole }, 'Show the whole map…')),
    h('p', { class: 'small muted', style: { margin: 0 } }, 'All numbers, how many readings each has, copying and clearing: on the Logs tab.'),
  ];
}
