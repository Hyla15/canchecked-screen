// The Logs tab's card with the correction maps: every cell of each, with how many readings it has, to copy and to
// clear. The dashboard collects them (GET /api/maps); how they are set is in the page they are on.

import { api } from '../api.js';
import { textColorOn } from '../model/color.js';
import { MAP_SHOWS, cellFactor, cellMeasured, cellText } from '../model/correction_map.js';
import { lookColors, normalizeLook } from '../model/gauge_design.js';
import { differentMaps, mapNotes } from '../model/map_items.js';
import { cellTone, mapColor, pointText } from '../model/map_panel.js';
import { catalogEntry } from '../model/own_values.js';
import { themeOf, valueDisplay } from '../model/screen.js';
import { shownUnit } from '../model/shown_unit.js';
import { numberCell, safeCell } from '../model/table_text.js';
import { shownNumber } from '../profile/units.js';
import { ask, copyText, h, replace, segmented } from '../ui.js';

const EVERY_MS = 4000;
const SHOWS = MAP_SHOWS.map((value) => ({ value, label: { factor: '1.05', percent: '+5 %', measured: 'Measured' }[value] }));

/** The cells of a map as the dashboard lists them, [place, count, sum, corrected, correction], all of them. */
export function cellsOf(o, list) {
  const cells = Array.from({ length: o.across.points.length * o.up.points.length }, () => ({ count: 0, sum: 0, corrected: 0, correction: 0 }));
  for (const [i, count, sum, corrected, correction] of list) if (cells[i]) cells[i] = { count, sum, corrected, correction };
  return cells;
}

/**
 * The map as a table: the highest point of the vertical axis on top, as on the screen, and in each cell its number
 * with the count of its readings. `name(key)`: { label, unit, decimals, shown(v) }; `measuredUnit`: 'afr', 'lambda' or ''.
 */
export function mapTable({ o, cells, shows, look, theme, name, measuredUnit }) {
  const colors = lookColors(normalizeLook({ ...look, design: 'map' }), theme);
  const behind = theme.background || '#000000';
  const [across, up, measured] = [name(o.across.key), name(o.up.key), name(o.measured)];
  const columns = o.across.points.length;
  const point = (d, v) => pointText(d.shown(v));
  const rows = o.up.points.map((v, row) => h('tr', null, h('th', { scope: 'row' }, point(up, v)),
    o.across.points.map((_, column) => {
      const cell = cells[row * columns + column];
      if (!cell.count) return h('td', { class: 'none' }, '·');
      const tone = cellTone(cell, { ...o, shows }, measuredUnit);
      const color = tone ? mapColor(colors, behind, tone) : '';
      return h('td', { style: color ? { background: color, color: textColorOn(color) } : null },
        h('b', null, cellText(cell, shows, measured.decimals)), h('small', null, String(shows === 'measured' ? cell.count : cell.corrected)));
    })));
  return h('table', { class: 'map-table' },
    h('thead', null, h('tr', null, h('th', { scope: 'col' }, '↑ / →'), o.across.points.map((v) => h('th', { scope: 'col' }, point(across, v))))),
    h('tbody', null, rows.reverse()));
}

/** The numbers of a map, or how many readings they are of, for a spreadsheet: cells between tabs. */
export function mapText({ o, cells, shows, name, comma, counts = false }) {
  const [across, up, measured] = [name(o.across.key), name(o.up.key), name(o.measured)];
  const title = (d) => (d.unit ? `${d.label} (${d.unit})` : d.label);
  const columns = o.across.points.length;
  const point = (d, v) => numberCell(Number(pointText(d.shown(v))), comma);
  const number = (cell) => {
    if (counts) return String(shows === 'measured' ? cell.count : cell.corrected);
    if (shows === 'measured') return numberCell(cellMeasured(cell), comma, measured.decimals);
    const factor = cellFactor(cell);
    return shows === 'factor' ? numberCell(factor, comma, 3) : numberCell(factor === null ? null : (factor - 1) * 100, comma, 1);
  };
  const lines = o.up.points.map((v, row) => [point(up, v), ...cells.slice(row * columns, (row + 1) * columns).map(number)]);
  return [[safeCell(`${title(up)} / ${title(across)}`), ...o.across.points.map((v) => point(across, v))], ...lines.reverse()]
    .map((line) => line.join('\t')).join('\n');
}

const COMMA_KEY = 'dash.comma';  // how a number is written for a spreadsheet, for the whole page

export function decimalComma() {
  try {
    return localStorage.getItem(COMMA_KEY) === '1';
  } catch (e) {
    return false;
  }
}

export function setDecimalComma(on) {
  try {
    localStorage.setItem(COMMA_KEY, on ? '1' : '0');
  } catch (e) {
    // storage blocked: asked again next time
  }
}

export function createMapsCard({ toast, navigate }) {
  const el = h('section', { class: 'card' });
  const shows = new Map();   // what the cells of a map show here, when that was changed
  let screen = null;         // display.json
  let cat = null;
  let maps = null;           // GET /api/maps
  let drawn = '';
  let comma = decimalComma();

  function name(key) {
    const unit = shownUnit(key, screen);
    const d = key ? valueDisplay(key, screen, cat) : { label: '--', unit: '', decimals: 1 };
    return { label: d.label, unit: d.unit, decimals: d.decimals, shown: (v) => shownNumber(unit, v) };
  }
  const entryOf = (key) => ({ unit: '', available: false, ...catalogEntry(key, screen, cat), label: name(key).label });

  function setScreen(config, catalog) {
    screen = config;
    cat = catalog;
    drawn = '';
    render();
  }

  async function refresh() {
    try {
      maps = (await api('GET', '/api/maps')).maps;
    } catch (e) {
      return;  // the bar at the top says that there is no connection
    }
    render();
  }

  async function copy(text, what) {
    if (await copyText(text)) toast(`Copied ${what}. Paste it in a spreadsheet.`, 'ok');
  }

  async function clearMap(id, readings) {
    const ok = await ask({
      title: 'Clear this map?',
      body: `${readings ? `Its ${readings} readings are` : 'What it collected is'} removed. This cannot be undone. Do it after you changed the VE table in the ECU: what was measured before says nothing about the new table.`,
      ok: 'Clear', danger: true,
    });
    if (!ok) return;
    try {
      await api('DELETE', `/api/maps/${id}`);
      toast('Cleared. The map starts again.', 'ok');
    } catch (e) {
      toast(e.message, 'bad');
    }
    await refresh();
  }

  function mapView({ key, it, pages }) {
    const now = maps.find((m) => m.live && m.key === key);
    const [across, up] = [name(it.across.key), name(it.up.key)];
    const head = h('div', { class: 'row between' },
      h('h3', { class: 'grow' }, `${up.label} / ${across.label}`), h('span', { class: 'small muted' }, `Page ${pages.map((p) => p + 1).join(', ')}`));
    const say = (text, bad) => h('p', { class: `small ${bad ? 'warn-text' : 'muted'}` }, text);
    if (!now || !now.loaded) return [head, say('Reading what was collected…')];
    const cells = cellsOf(it, now.cells);
    const mode = shows.get(key) || it.shows;
    const readings = cells.reduce((n, c) => n + c.count, 0);
    const view = { o: it, cells, shows: mode, name };
    const title = (d) => (d.unit ? `${d.label} (${d.unit})` : d.label);
    return [
      head,
      now.problem ? say(`What was saved could not be read (${now.problem}). The map started again.`, true) : null,
      ...mapNotes(it, entryOf, { odd: now.odd }).map((n) => say(n.text, n.bad)),
      h('div', { class: 'field' }, segmented(SHOWS, mode, (v) => { shows.set(key, v); draw(); }, { label: 'The cells show' })),
      h('div', { class: 'map-scroll', tabindex: '0', role: 'region', 'aria-label': 'The whole map', 'data-map': now.id },
        mapTable({ ...view, look: it.look, theme: themeOf(screen, screen.pages[pages[0]]), measuredUnit: now.measuredUnit })),
      say(`Upwards: ${title(up)}. To the right: ${title(across)}. The small number is how many readings a cell has, ten a second at most.${readings ? '' : ' Nothing was collected yet.'}`),
      h('div', { class: 'row wrap-row' },
        h('button', { class: 'small', disabled: !readings, onclick: () => copy(mapText({ ...view, comma }), 'the numbers') }, 'Copy the numbers'),
        h('button', { class: 'small', disabled: !readings, onclick: () => copy(mapText({ ...view, comma, counts: true }), 'the counts') }, 'Copy the counts'),
        h('button', { class: 'small danger', disabled: !readings, onclick: () => clearMap(now.id, readings) }, 'Clear…')),
    ];
  }

  function draw() {
    const live = differentMaps(screen);
    const old = maps.filter((m) => !m.live);
    // The table stays where it was scrolled to.
    const at = new Map([...el.querySelectorAll('.map-scroll')].map((s) => [s.dataset.map, [s.scrollLeft, s.scrollTop]]));
    replace(el, h('h2', null, live.length > 1 ? 'Correction maps' : 'Correction map'),
      live.length ? null : [
        h('p', { class: 'muted' }, 'There is no map on a page yet. It shows per cell of RPM and throttle how far the measured mixture was off, and collects that while you drive.'),
        h('p', { class: 'small muted' }, 'On the Display tab: choose a page with the layout "Your own", and add "Correction map".'),
        h('button', { onclick: () => navigate('display') }, 'To the Display tab')],
      live.map((m) => h('div', { class: 'stack map-block' }, mapView(m))),
      live.length ? h('div', { class: 'row between' }, h('span', { class: 'small muted' }, 'Copied numbers are written as'),
        segmented([{ value: false, label: '1.05' }, { value: true, label: '1,05' }], comma, (on) => { comma = on; setDecimalComma(on); draw(); }, { label: 'Decimals of copied numbers' })) : null,
      old.length ? h('details', null,
        h('summary', { class: 'small' }, `${old.length} earlier map${old.length === 1 ? '' : 's'} that no page has any more`),
        h('p', { class: 'small muted' }, 'The numbers come back when a page gets the same map again. They take a few KB each, and the dashboard keeps eight maps at most.'),
        old.map((m) => h('div', { class: 'row between' }, h('span', { class: 'mono small' }, m.id),
          h('button', { class: 'small danger', onclick: () => clearMap(m.id, 0) }, 'Clear…')))) : null);
    for (const s of el.querySelectorAll('.map-scroll')) if (at.has(s.dataset.map)) [s.scrollLeft, s.scrollTop] = at.get(s.dataset.map);
  }

  // Only when something is different: a table that is drawn again takes what was selected in it.
  function render() {
    if (!screen || !maps) return;
    const now = JSON.stringify(maps);
    if (now === drawn) return;
    drawn = now;
    draw();
  }

  replace(el, h('h2', null, 'Correction map'), h('p', { class: 'muted' }, 'Loading…'));
  const timer = setInterval(() => { if (document.visibilityState === 'visible') refresh(); }, EVERY_MS);
  return { el, setScreen, refresh, leave: () => clearInterval(timer) };
}
