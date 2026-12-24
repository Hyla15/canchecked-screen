// One log on the Logs tab: its values as lines over time, to zoom and to move, with the marks and the gaps; a table for a
// spreadsheet; and the correction map of it, with the rules of the maps on the screen. The log may come from a file that somebody
// gave you: every text in it goes on the page as text (h(), svg()), never as HTML.

import { NEW_MAP } from '../model/correction_map.js';
import { asLogged, mapOfLog, markName } from '../model/log_use.js';
import {
  LEAST_VIEW_MS, MOST_LINES, clockText, firstLines, linePath, moved, rangeIn, sampleAt, scaleFor, timeTicks, zoomed,
} from '../model/log_view.js';
import { differentMaps } from '../model/map_items.js';
import { themeOf } from '../model/screen.js';
import { copyText, fmtValue, h, replace, segmented, svg } from '../ui.js';
import { mapTable, mapText } from './maps_card.js';

// Checked for the surface of a card (#171a1f): apart for everybody, also next to each other. A value keeps its own.
const COLORS = ['#338ced', '#e76624', '#00a888', '#d28e05', '#e24d8b', '#0aac23', '#9887ef', '#eb6263'];
const LANE = 76;       // the height of one line
const TOGETHER = 260;  // and of all in one
const AXIS = 22;
const TAP_PX = 8;
const MOST_MARKS = 300;  // buttons; the graph has them all

/** `about`: { id, name, title }; `showOf(value)`: how the page shows a value; `screen`: display.json; `save()`: the download. */
export function createLogView({ log, about, showOf = asLogged, screen, toast, back, save }) {
  const whole = { from: log.times[0], to: Math.max(log.times.at(-1), log.times[0] + LEAST_VIEW_MS) };
  const zero = whole.from;
  let view = { ...whole };
  let together = false;
  let shown = firstLines(log);       // which values, by their place in the log
  const slots = new Map(shown.map((i, slot) => [i, slot]));  // and the colour of each
  let cursor = null;                 // a time
  let width = 340;
  const show = log.values.map(showOf);
  const chart = h('div', { class: 'log-chart', tabindex: '0', role: 'group', 'aria-label': 'The graph. Arrow keys move the line, plus and minus zoom.' });
  const readout = h('div', { class: 'log-readout' });
  const place = h('span', { class: 'small muted', 'aria-live': 'polite' });
  const picker = h('div', { class: 'log-values' });
  const el = h('div', { class: 'stack' });

  const colorOf = (i) => COLORS[slots.get(i) ?? 0];
  const number = (i, v) => (v === null || Number.isNaN(v) ? '--' : fmtValue(show[i].shown(v), show[i].decimals));
  const xOf = (ms) => ((ms - view.from) / (view.to - view.from || 1)) * width;
  const timeOf = (x) => view.from + (x / width) * (view.to - view.from);

  // ---- the graph ----------------------------------------------------------------------------------------------

  function lines() {
    const inner = [];
    const boxes = together ? shown.map(() => ({ x: 0, y: 10, w: width, h: TOGETHER - 20 }))
      : shown.map((_, n) => ({ x: 0, y: n * LANE + 20, w: width, h: LANE - 26 }));
    const height = (together ? TOGETHER : Math.max(1, shown.length) * LANE);
    for (const g of log.gaps) {
      if (g.to < view.from || g.from > view.to) continue;
      const [a, b] = [Math.max(0, xOf(g.from)), Math.min(width, xOf(g.to))];
      inner.push(svg('rect', { class: 'log-gap', x: a.toFixed(1), y: 0, width: Math.max(1, b - a).toFixed(1), height }));
    }
    for (const t of timeTicks(view, zero, Math.max(2, Math.floor(width / 70)))) {
      const x = xOf(t.ms);
      inner.push(svg('line', { class: 'log-grid', x1: x, x2: x, y1: 0, y2: height }));
      const anchor = x < 18 ? 'start' : (x > width - 18 ? 'end' : 'middle');
      inner.push(svg('text', { class: 'log-tick', x, y: height + 15, 'text-anchor': anchor }, t.text));
    }
    shown.forEach((i, n) => {
      const value = log.values[i];
      const range = rangeIn(log, value, view);
      const box = boxes[n];
      if (!together && n > 0) inner.push(svg('line', { class: 'log-lane', x1: 0, x2: width, y1: n * LANE, y2: n * LANE }));
      if (range) inner.push(svg('path', { class: 'log-line', d: linePath(log, value, view, scaleFor(range, value.decimals), box), stroke: colorOf(i) }));
      if (together) return;
      inner.push(svg('line', { x1: 2, x2: 14, y1: box.y - 10, y2: box.y - 10, stroke: colorOf(i), 'stroke-width': 3, 'stroke-linecap': 'round' }));
      const name = show[i].unit ? `${show[i].label} (${show[i].unit})` : show[i].label;
      const most = Math.max(8, Math.floor((width - 20) / 7));  // a log can be from anybody
      inner.push(svg('text', { class: 'log-name', x: 20, y: box.y - 6 }, name.length > most ? `${name.slice(0, most - 1)}…` : name));
      if (range) inner.push(svg('text', { class: 'log-tick', x: width, y: box.y - 6, 'text-anchor': 'end' }, `${number(i, range.min)} – ${number(i, range.max)}`));
    });
    for (const m of log.marks) {
      if (m.ms < view.from || m.ms > view.to) continue;
      const x = xOf(m.ms);
      inner.push(svg('g', { class: `log-mark ${m.kind}` }, svg('title', null, markName(m)),
        svg('line', { x1: x, x2: x, y1: 0, y2: height }), svg('path', { d: `M${x} ${height}l-5 6h10z` })));
    }
    if (cursor !== null && cursor >= view.from && cursor <= view.to) {
      const x = xOf(cursor);
      inner.push(svg('line', { class: 'log-cursor', x1: x, x2: x, y1: 0, y2: height }));
      const at = sampleAt(log, cursor);
      shown.forEach((i, n) => {
        const v = at < 0 ? NaN : log.values[i].data[at];
        const range = rangeIn(log, log.values[i], view);
        if (Number.isNaN(v) || !range) return;
        const s = scaleFor(range, log.values[i].decimals);
        const y = boxes[n].y + boxes[n].h * (1 - (v - s.min) / (s.max - s.min));
        inner.push(svg('circle', { class: 'log-dot', cx: x, cy: y, r: 4, fill: colorOf(i) }));
      });
    }
    return svg('svg', { viewBox: `0 0 ${width} ${height + AXIS}`, width: '100%', height: height + AXIS, 'aria-hidden': 'true' }, ...inner);
  }

  function drawChart() {
    replace(chart, lines());
    const at = cursor === null ? -1 : sampleAt(log, cursor);
    // The names with their numbers: the legend, and what the graph says without having to see it.
    replace(readout, shown.map((i) => {
      const range = rangeIn(log, log.values[i], view);
      return h('div', { class: 'log-row' }, h('span', { class: 'log-key', style: { background: colorOf(i) }, 'aria-hidden': 'true' }),
        h('b', null, at < 0 ? '--' : number(i, log.values[i].data[at])), h('span', { class: 'grow' }, show[i].unit ? `${show[i].label} (${show[i].unit})` : show[i].label),
        h('span', { class: 'small muted' }, range ? `${number(i, range.min)} – ${number(i, range.max)}` : 'not there'));
    }));
    const part = `${clockText(view.from - zero)} – ${clockText(view.to - zero)}`;
    place.textContent = cursor === null ? part : `At ${clockText(cursor - zero, true)}, of ${part}`;
  }
  // Once for each picture of the screen, however quick a finger moves.
  let waits = false;
  function soon() {
    if (waits) return;
    waits = true;
    requestAnimationFrame(() => { waits = false; if (el.isConnected) drawChart(); });
  }

  const zoom = (factor, at) => { view = zoomed(view, whole, factor, at); soon(); };

  // One finger moves it to the sides (up and down scrolls the page), two zoom, and a tap puts the line there.
  const fingers = new Map();
  let began = null;
  const xIn = (e) => e.clientX - chart.getBoundingClientRect().left;
  chart.addEventListener('pointerdown', (e) => {
    fingers.set(e.pointerId, xIn(e));
    chart.setPointerCapture?.(e.pointerId);
    began = { x: xIn(e), view, moved: fingers.size > 1, spread: spread() };
  });
  function spread() {
    const [a, b] = [...fingers.values()];
    return b === undefined ? null : { size: Math.max(20, Math.abs(a - b)), middle: (a + b) / 2 };
  }
  chart.addEventListener('pointermove', (e) => {
    if (!fingers.has(e.pointerId)) {
      if (e.pointerType === 'mouse') { cursor = Math.max(whole.from, Math.min(whole.to, timeOf(xIn(e)))); soon(); }
      return;
    }
    fingers.set(e.pointerId, xIn(e));
    const now = spread();
    if (now && began.spread) {
      const at = began.view.from + (began.spread.middle / width) * (began.view.to - began.view.from);
      const next = zoomed(began.view, whole, began.spread.size / now.size, at);
      view = moved(next, whole, ((began.spread.middle - now.middle) / width) * (next.to - next.from));
      began.moved = true;
      soon();
      return;
    }
    const dx = xIn(e) - began.x;
    if (!began.moved && Math.abs(dx) < TAP_PX) return;
    began.moved = true;
    view = moved(began.view, whole, (-dx / width) * (began.view.to - began.view.from));
    soon();
  });
  const up = (e) => {
    if (!fingers.delete(e.pointerId)) return;
    if (!began.moved && e.type === 'pointerup') { cursor = Math.max(whole.from, Math.min(whole.to, timeOf(xIn(e)))); soon(); }
    // A finger that stays goes on from here.
    if (fingers.size) began = { x: [...fingers.values()][0], view, moved: true, spread: null };
  };
  chart.addEventListener('pointerup', up);
  chart.addEventListener('pointercancel', up);
  chart.addEventListener('wheel', (e) => {
    if (!e.ctrlKey) return;  // two fingers on a touchpad; the wheel alone scrolls the page
    e.preventDefault();
    zoom(Math.exp(e.deltaY / 200), timeOf(xIn(e)));
  }, { passive: false });
  chart.addEventListener('keydown', (e) => {
    const step = (view.to - view.from) / (e.shiftKey ? 10 : 100);
    if (e.key === '+' || e.key === '=') zoom(0.5, lineInView());
    else if (e.key === '-') zoom(2, lineInView());
    else if (e.key === 'ArrowLeft' || e.key === 'ArrowRight') {
      const to = (cursor ?? (view.from + view.to) / 2) + (e.key === 'ArrowLeft' ? -step : step);
      cursor = Math.max(whole.from, Math.min(whole.to, to));
      if (cursor < view.from || cursor > view.to) view = moved(view, whole, cursor < view.from ? cursor - view.from : cursor - view.to);
      soon();
    } else return;
    e.preventDefault();
  });

  // What the buttons zoom to: the line, but not one that was left behind.
  const lineInView = () => (cursor !== null && cursor >= view.from && cursor <= view.to ? cursor : undefined);

  // A time in the middle, close enough to see what happened there.
  function goTo(ms) {
    cursor = ms;
    const length = Math.min(whole.to - whole.from, Math.max(1000, Math.min(view.to - view.from, 30000)));
    view = moved({ from: ms - length / 2, to: ms + length / 2 }, whole, 0);
    drawChart();
    chart.scrollIntoView?.({ block: 'nearest' });
  }

  // ---- which values --------------------------------------------------------------------------------------------

  function pick(i, on) {
    if (on) {
      const taken = new Set(slots.values());
      slots.set(i, COLORS.findIndex((_, slot) => !taken.has(slot)));
      shown = [...shown, i];
    } else {
      slots.delete(i);
      shown = shown.filter((x) => x !== i);
    }
    drawPicker();
    drawChart();
  }
  function drawPicker() {
    replace(picker, log.values.map((v, i) => {
      const on = shown.includes(i);
      return h('label', { class: 'check' },
        h('input', { type: 'checkbox', checked: on, disabled: !on && shown.length >= MOST_LINES, onchange: (e) => pick(i, e.target.checked) }),
        h('span', null, show[i].label, show[i].unit ? h('span', { class: 'muted' }, ` ${show[i].unit}`) : null));
    }));
  }

  // ---- its correction map -----------------------------------------------------------------------------------------

  const maps = screen ? differentMaps(screen) : [];
  const mapBox = h('details', { class: 'card', ontoggle: () => { if (mapBox.open && !mapBox.dataset.made) drawMap(0); } }, h('summary', null, h('h2', null, 'Correction map of this log')), h('p', { class: 'muted' }, 'One moment…'));
  function name(key) {
    const i = log.values.findIndex((v) => v.key === key);
    return i >= 0 ? show[i] : { label: key || '--', unit: '', decimals: 1, shown: (v) => v };
  }
  function drawMap(which) {
    mapBox.dataset.made = '1';
    const { it, pages } = maps[which] || { it: NEW_MAP, pages: [0] };
    const { o, cells, units, missing, odd } = mapOfLog(log, it);
    const readings = cells.reduce((n, c) => n + c.count, 0);
    const mode = mapBox.dataset.shows || it.shows;
    const title = (d) => (d.unit ? `${d.label} (${d.unit})` : d.label);
    const say = (text, bad) => h('p', { class: `small ${bad ? 'warn-text' : 'muted'}` }, text);
    replace(mapBox, h('summary', null, h('h2', null, 'Correction map of this log')),
      h('div', { class: 'stack' },
        maps.length > 1 ? h('div', { class: 'field' }, h('span', null, 'As the map on'), segmented(maps.map((m, value) => ({ value, label: `Page ${m.pages.map((p) => p + 1).join(', ')}` })), which, drawMap, { wrap: true, label: 'Which map' })) : null,
        say(maps.length ? 'With the points and the rules of the map on the page.' : 'No page has a map, so this is with the usual points and rules.'),
        missing.length ? say(`This log does not have ${missing.map((k) => name(k).label).join(', ')}, which the map needs.`, true) : null,
        odd ? say('The correction makes no sense: measured and wanted are probably not of the same kind.', true) : null,
        h('div', { class: 'field' }, segmented([{ value: 'factor', label: '1.05' }, { value: 'percent', label: '+5 %' }, { value: 'measured', label: 'Measured' }], mode,
          (v) => { mapBox.dataset.shows = v; drawMap(which); }, { label: 'The cells show' })),
        readings ? h('div', { class: 'map-scroll', tabindex: '0', role: 'region', 'aria-label': 'The map of this log' },
          mapTable({ o, cells, shows: mode, look: it.look, theme: screen ? themeOf(screen, screen.pages[pages[0]]) : {}, name, measuredUnit: units.measured })) : null,
        say(readings ? `Upwards: ${title(name(o.up.key))}. To the right: ${title(name(o.across.key))}. ${readings} readings.` : 'Nothing in this log counts for the map: see its rules on the Display tab, such as how warm the engine must be.'),
        readings ? h('div', { class: 'row' }, h('button', { class: 'small', onclick: async () => {
          if (await copyText(mapText({ o, cells, shows: mode, name }))) toast('Copied the numbers. Paste it in a spreadsheet.', 'ok');
        } }, 'Copy the numbers')) : null));
  }

  // ---- the page -----------------------------------------------------------------------------------------------------

  function draw() {
    const lost = log.gaps.reduce((n, g) => n + g.to - g.from, 0);
    replace(el,
      h('div', { class: 'card' },
        h('div', { class: 'row' }, h('button', { class: 'small', onclick: back }, '‹ All logs'), h('h2', { class: 'grow log-title' }, about.title)),
        h('p', { class: 'small muted' }, [about.id ? '' : 'A file from this phone', log.profile, `${clockText(whole.to - whole.from)} long`, `${log.values.length} values, ${Math.round(1000 / log.everyMs)} times a second`].filter(Boolean).join(' · ')),
        log.damaged ? h('p', { class: 'small warn-text' }, 'A part of this log is damaged and left out.') : null,
        lost ? h('p', { class: 'small warn-text' }, `For ${(lost / 1000).toFixed(1)} s the dashboard could not keep up with writing: the grey parts.`) : null,
        h('div', { class: 'field' }, segmented([{ value: false, label: 'Separate' }, { value: true, label: 'Together' }], together, (v) => { together = v; draw(); }, { label: 'How the lines are drawn' })),
        together ? h('p', { class: 'small muted' }, 'Each line has its own scale: from its lowest to its highest in view.') : null,
        chart, h('p', null, place),
        h('div', { class: 'row log-zoom' },
          h('button', { class: 'small grow', 'aria-label': 'Zoom out', onclick: () => zoom(2, lineInView()) }, '−'),
          h('button', { class: 'small grow', 'aria-label': 'Zoom in', onclick: () => zoom(0.5, lineInView()) }, '+'),
          h('button', { class: 'small grow', onclick: () => { view = { ...whole }; soon(); } }, 'All')),
        readout,
        h('details', null, h('summary', { class: 'small' }, `Choose the values (${MOST_LINES} at most)`), picker),
        log.marks.length ? h('div', { class: 'field' }, h('span', null, log.marks.length > MOST_MARKS ? `Marks: the first ${MOST_MARKS} of ${log.marks.length}` : 'Marks'),
          h('div', { class: 'log-marks' }, log.marks.slice(0, MOST_MARKS).map((m) => h('button', { class: `small ${m.kind}`, onclick: () => goTo(m.ms) }, `${clockText(m.ms - zero)} ${markName(m)}`)))) : null,
        h('div', { class: 'row log-save' }, h('button', { onclick: save }, 'Download…'))),
      mapBox);
    drawPicker();
    drawChart();
  }

  function measure() {
    const w = Math.round(chart.getBoundingClientRect().width);
    if (w < 50 || w === width) return;
    width = w;
    drawChart();
  }
  draw();
  window.addEventListener('resize', measure);
  return { el, measure, leave: () => window.removeEventListener('resize', measure) };
}
