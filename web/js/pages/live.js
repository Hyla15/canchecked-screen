// Live: the values as the dashboard reads them, which page the screen shows, and buttons
// that act like the knob. A value that stays outside what its channel can plausibly be
// (catalog min/max) is marked: usually the profile maps the wrong signal or unit.
// The demo switch does not wait for the live messages: it reads /api/info when the page
// opens, so it is there even when the WebSocket stays silent.

import { api, repeat } from '../api.js';
import { busErrorsText, busModeText, busStateText } from '../model/bus_errors.js';
import { shownUnit } from '../model/shown_unit.js';
import { valueDisplay } from '../model/value_display.js';
import { shownNumber } from '../profile/units.js';
import { fmtValue, h, kvRows, replace, switchRow } from '../ui.js';

const ODD_AFTER_MS = 1000;
const RETRY_MS = 3000;  // between tries to get the value list

const NAV = [
  { a: 'up', label: '▲', title: 'Up: brighter' },
  { a: 'left', label: '◀', title: 'Left: previous page' },
  { a: 'click', label: '●', title: 'Click: take an alert off the whole screen; without one, the highest and lowest values start again' },
  { a: 'right', label: '▶', title: 'Right: next page' },
  { a: 'down', label: '▼', title: 'Down: dimmer' },
];

export async function mount(view, ctx) {
  const { live, catalog, toast, navigate } = ctx;
  let cat = null;
  let config = null;  // display.json, for the units
  let tiles = [];
  let lastMsg = null;
  let demoBusy = false;
  let demoOn = null;       // as the dashboard has it; null: not known yet
  let demoFromLive = false;  // a live message told it (newer than /api/info)

  const pageInfo = h('div', { class: 'grow' }, 'Page');
  const pageDots = h('div', { class: 'row', style: { marginTop: '10px' } });
  const prevBtn = h('button', { class: 'icon', 'aria-label': 'Previous page', onclick: () => step(-1) }, '◀');
  const nextBtn = h('button', { class: 'icon', 'aria-label': 'Next page', onclick: () => step(1) }, '▶');
  const valuesGrid = h('div', { class: 'values' });
  const noSignals = h('div', { class: 'banner banner-warn', role: 'status', hidden: true, style: { margin: '0 0 12px' } });
  const profileNote = h('p', { class: 'small muted' });
  const canInfo = h('dl', { class: 'kv small' });
  const demoHost = h('div');

  replace(view,
    h('section', { class: 'card' },
      h('div', { class: 'row' }, prevBtn, pageInfo, nextBtn),
      pageDots),
    h('section', null,
      h('div', { class: 'row between' }, h('h2', null, 'Values'), profileNote),
      noSignals,
      valuesGrid),
    h('div', { style: { height: '14px' } }),
    h('details', { class: 'card' },
      h('summary', null, 'Remote control'),
      h('p', { class: 'small muted' }, 'These buttons do what the knob and the touch screen do: left and right change the page, up and down change the brightness, the middle (a double tap on the screen) takes an alert that flashes or colours the whole screen off it, or else starts the highest and lowest values again.'),
      h('div', { class: 'remote' }, NAV.map((n) => h('button', {
        class: n.a, title: n.title, 'aria-label': n.title, onclick: () => nav(n.a),
      }, n.label)))),
    h('section', { class: 'card' }, demoHost),
    h('details', { class: 'card' },
      h('summary', null, 'CAN bus'),
      canInfo));

  async function step(dir) {
    if (!lastMsg || !lastMsg.pages) return;
    const n = lastMsg.pages;
    await showPage((lastMsg.page + dir + n) % n);
  }

  async function showPage(index) {
    try {
      await api('POST', '/api/page', { index });
    } catch (e) {
      toast(e.message, 'bad');
    }
  }

  async function nav(action) {
    try {
      await api('POST', '/api/nav', { action });
    } catch (e) {
      toast(e.message, 'bad');
    }
  }

  // The switch shows `on`. `force` draws it again even when that did not change (the
  // checkbox may show a tap that did not go through).
  function showDemo(on, force = false) {
    if (on === demoOn && !force) return;
    demoOn = on;
    replace(demoHost, switchRow('Demo values', on, setDemo,
      'Moving test values instead of CAN data, to try the screen at home.'));
  }

  async function setDemo(on) {
    if (demoBusy) {
      showDemo(demoOn, true);
      return;
    }
    demoBusy = true;
    try {
      await api('POST', '/api/demo', { on });
      showDemo(on);
      toast(on ? 'Demo values on: the screen shows moving test values.' : 'Demo values off.', 'ok');
    } catch (e) {
      showDemo(demoOn, true);
      toast(e.message, 'bad');
    } finally {
      demoBusy = false;
    }
  }

  async function loadDemo() {
    try {
      const info = await api('GET', '/api/info');
      if (!demoFromLive && !demoBusy) showDemo(!!info.demo);
    } catch (e) {
      if (demoOn === null) showDemo(false);  // still a switch to try
    }
  }

  function buildTiles() {
    tiles = [];
    const values = cat ? cat.values : [];
    replace(valuesGrid, ...values.map((v, slot) => {
      const chosen = shownUnit(v.key, config);
      const { unit, decimals } = chosen ? valueDisplay(v.key, config, cat) : v;
      const num = h('span', { class: 'num' }, '--');
      const end = (n) => fmtValue(shownNumber(chosen, n), decimals);
      const ranged = Number.isFinite(v.min) && Number.isFinite(v.max);
      const odd = ranged ? h('div', { class: 'note odd', hidden: true },
        `Outside ${end(v.min)} to ${end(v.max)}${unit ? ` ${unit}` : ''}: check the profile`) : null;
      const tile = h('div', { class: `value${v.available ? '' : ' missing'}` },
        h('div', { class: 'label', title: v.label }, v.label),
        h('div', null, num, unit ? h('span', { class: 'unit' }, unit) : null),
        v.available ? null : h('div', { class: 'note' }, 'Not in the CAN data of this profile'),
        odd);
      tiles[slot] = {
        num, tile, chosen, decimals, shown: null, odd, min: ranged ? v.min : null, max: ranged ? v.max : null,
        outSince: 0, isOdd: false,
      };
      return tile;
    }));
    profileNote.textContent = cat ? cat.profile.name : '';
    // A profile that was made without a DBC, or of which nothing was recognised: nobody has to find out in the car.
    noSignals.hidden = !cat || !cat.profile.id || values.some((v) => v.available && v.signal);
    if (!noSignals.hidden) {
      replace(noSignals, h('div', null, `The profile "${cat.profile.name}" has no signals of an ECU yet, so there are no engine values and NO ALERTS. `
        + 'Choose the profile of your ECU, or upload its DBC file.'),
      h('div', { class: 'row' }, h('button', { class: 'small', onclick: () => navigate('profiles') }, 'Open Profiles')));
    }
  }

  function renderPages(n, page, rule) {
    pageInfo.textContent = `Screen shows page ${page + 1} of ${n}${rule ? `, by rule ${rule}` : ''}`;
    prevBtn.disabled = nextBtn.disabled = n < 2;
    if (pageDots.childElementCount === n && pageDots.dataset.page === String(page)) return;
    pageDots.dataset.page = String(page);
    replace(pageDots, ...Array.from({ length: n }, (_, i) => h('button', {
      class: `small ${i === page ? 'primary' : ''}`, 'aria-pressed': String(i === page),
      onclick: () => showPage(i),
    }, String(i + 1))));
  }

  function render(msg) {
    lastMsg = msg;
    renderPages(msg.pages || 1, msg.page, msg.rule);
    const values = msg.v || [];
    // Of another profile than the names on the page: those come in a moment, and until then the last numbers stay.
    for (let i = 0; i < tiles.length && msg.pg === namesPg; i++) {
      const t = tiles[i];
      if (!t) continue;
      const v = values[i];
      const text = fmtValue(shownNumber(t.chosen, v), t.decimals);
      if (text !== t.shown) {
        t.num.textContent = text;
        t.shown = text;
        t.tile.classList.toggle('stale', v === null || v === undefined);
      }
      if (t.odd) {
        const now = performance.now();
        const out = !msg.demo && Number.isFinite(v) && (v < t.min || v > t.max);
        if (!out) t.outSince = 0;
        else if (!t.outSince) t.outSince = now;
        const isOdd = out && now - t.outSince >= ODD_AFTER_MS;
        if (isOdd !== t.isOdd) {
          t.isOdd = isOdd;
          t.odd.hidden = !isOdd;
          t.tile.classList.toggle('odd', isOdd);
        }
      }
    }
    const can = msg.can || {};
    const rows = [
      ['State', busStateText(can)],
      ['Speed', can.kbps ? `${can.kbps} kbit/s` : 'not known yet'],
      ['Mode', busModeText(can)],
      ['Frames', String(can.rx ?? 0)],
      ['Data', can.data ? 'Receiving' : 'Nothing in the last half second'],
      ['Errors', busErrorsText(can)],
    ];
    if (canInfo.dataset.text !== JSON.stringify(rows)) {
      canInfo.dataset.text = JSON.stringify(rows);
      replace(canInfo, kvRows(rows));
    }
    if (!demoBusy) {  // a message from before the switch was set would flip it back
      demoFromLive = true;
      showDemo(!!msg.demo);
    }
  }

  let namesPg = null;  // the profile that the tiles are of
  async function loadCatalog(force) {
    try {
      const [values, screen] = await Promise.all([catalog.get(force), api('GET', '/api/screen')]);
      cat = values;
      namesPg = values.pg;
      config = screen.config;
    } catch (e) {
      cat = null;
      replace(valuesGrid, h('p', { class: 'muted' }, e.message));
      return;
    }
    buildTiles();
    if (lastMsg) render(lastMsg);
    else if (config.pages?.length) renderPages(config.pages.length, config.activePage || 0);  // so nothing moves at the first message
  }

  loadDemo();
  await loadCatalog(false);
  const stopRetry = repeat(() => (cat ? null : loadCatalog(true)), RETRY_MS);
  const off = live.on((msg) => {
    if (msg.t !== 'live') return;
    if (cat && msg.pg !== cat.pg) {
      cat = { ...cat, pg: msg.pg };  // fetch once
      loadCatalog(true);
    }
    render(msg);
  });
  // The last numbers stay readable, but may not look like those of now.
  const offState = live.onState((state) => valuesGrid.classList.toggle('old', state === 'reconnecting'));
  return () => {
    off();
    offState();
    stopRetry();
  };
}
