// Display: pages and their layouts, which value goes where, the value list (label, unit,
// decimals, on/off), the shift lights, the startup screen, the colours and page backgrounds
// (picture, GIF, animal) and the screen (brightness, rotation, refresh speed, pixel shift).
// Edits stay in a draft until Save; the brightness and rotation apply at once. A page with the
// layout "Your own" is edited by dragging (pages/layout_editor.js), its gauges' designs too.

import { api, download, upload } from '../api.js';
import { decodeAnimation, rgbFrom565 } from '../model/boot_anim.js';
import { decodeGif } from '../model/gif.js';
import { ANIMALS, SECONDS_MAX, SECONDS_MIN, normalizeStartup } from '../model/startup.js';
import {
  FITS, MAX_UPLOAD_BYTES, buildStartupAnimation, screenOf,
} from '../model/startup_upload.js';
import { loadSignals as loadProfileSignals } from '../model/signals.js';
import { clearDraft, loadDraft, saveDraft } from '../store.js';
import { CUSTOM_ID, emptyCustom, fromPreview, itemSummary } from '../model/custom_layout.js';
import { createLayoutEditor } from './layout_editor.js';
import { gaugeSvg } from './gauge_svg.js';
import {
  createBackgroundView, forgetBackgroundFile, loadBackgroundFile, previewCar,
} from './background_view.js';
import { DEFAULT_LOOK, storedLook } from '../model/gauge_design.js';
import { carMood } from '../model/critters.js';
import {
  ANIMALS as CRITTER_ANIMALS, ANIMAL_SIZES, BACKGROUND_FILES, BACKGROUND_TYPES, MAX_DARKEN, normalizeBackground,
  storedBackground, usesFile,
} from '../model/background.js';
import {
  STYLES, gaugeScale, gaugeZones, hasDial,
} from '../model/gauge.js';
import {
  RPM_DEFAULT, RPM_MAX, RPM_MIN, dotColor, normalizeShiftLight, shiftLightDots, stepSummary,
} from '../model/shift_light.js';
import {
  ask, debounce, field, h, replace, segmented, svg, switchRow,
} from '../ui.js';
import {
  ALERT_STYLES, MAX_ALERTS, MAX_ALERT_TEXT, addAlert, alertSummary, bitNames, findSignalDef, removeAlert,
  setAlert,
} from '../model/screen.js';
import {
  DEFAULT_THEME, MAX_PAGES, REFRESH_MAX, addPage, addValue, addableValues, canonical, clampRefresh,
  clone, commonStyle, movePage, moveItem, refreshText, removePage, removeValue, sameConfig, setAllStyles, setAuto,
  setSlot, setSlotStyle, setValueEnabled, setValueOverride, slotLabel, slotStyle, switchLayout, valueDisplay,
} from '../model/screen.js';

const DRAFT_KEY = 'display';
const BG_GIF_MS = 20000;  // a background GIF runs at most this long before it loops
const STILL = { enabled: false, speed: 10, rpm: 2500 };  // "Still while driving", as the firmware
// What the animals do when asked ("Try it"), per animal.
const TRIES = {
  raccoon: [['bin', 'Rubbish bin'], ['steal', 'Steal']],
  cat: [['butterfly', 'Butterfly'], ['laser', 'Laser dot'], ['roll', 'Roll over'], ['sleep', 'Sleep']],
  monkey: [['banana', 'Banana'], ['flip', 'Somersault'], ['scratch', 'Scratch']],
};
// The theme colours shown under "Background and colours". The needle colour of the theme is
// not among them: a needle's colour is part of the gauge's look (the item panel of "Your own"),
// where Classic starts from the theme's needle colour.
const THEME_FIELDS = [
  ['background', 'Background'], ['value', 'Numbers'], ['label', 'Labels'], ['unit', 'Units'], ['bar', 'Bars'],
];
// The page-wide choice above the slots: one style for all of them.
const PAGE_STYLES = [
  { value: 'number', label: 'Numbers' }, { value: 'gauge', label: 'Gauges' }, { value: 'both', label: 'Both' },
];

let dirtyNow = () => false;

export function isDirty() {
  return dirtyNow();
}

export async function mount(view, ctx) {
  const { live, catalog, toast } = ctx;
  const st = {
    gen: null,        // runtime generation of `base`
    base: null,       // display.json as the dashboard has it
    draft: null,      // edited copy
    selected: 0,      // page being edited
    layouts: null,    // GET /api/layouts
    cat: null,        // GET /api/catalog
    signals: null,    // GET /api/signals (loaded when adding a value)
    preview: null,    // POST /api/preview of the selected page
    device: null,     // GET /api/device
    conflict: null,   // display.json changed elsewhere while there are edits
    openValue: null,  // key of the value whose editor is open
    bgPage: 0,        // the page whose background "Background and colours" shows
    saving: false,
  };

  const dirty = () => st.draft && st.base && !sameConfig(st.draft, st.base);
  dirtyNow = dirty;

  // The editor of a custom page; kept while it is shown, so selection and undo survive.
  let editor = null;
  let editorFor = null;  // the "custom" object it edits
  const backdrops = new Map();  // page index -> its background in the previews
  const bgVersions = new Map(); // background file id -> uploads in this visit (the previews fetch it again)
  let bgFiles = null;           // GET /api/background, or a promise of it
  let bgUpload = null;          // a picture or GIF chosen for a page background, being converted or uploaded
  let bgView = null;            // the background preview in "Background and colours"

  // Page structure
  const conflictHost = h('div');
  const pagesHost = h('section', { class: 'card' });
  const editorHost = h('section', { class: 'card' });
  const valuesHost = h('details', { class: 'card' });
  const shiftHost = h('details', { class: 'card' });
  const startupHost = h('details', { class: 'card' });
  const lookHost = h('details', { class: 'card' });
  const screenHost = h('details', { class: 'card' });
  const saveBar = h('div', { class: 'savebar', hidden: true });
  replace(view, conflictHost, pagesHost, editorHost, valuesHost, shiftHost, startupHost, lookHost, screenHost);
  document.body.append(saveBar);

  // ---- loading -----------------------------------------------------------------------

  async function loadAll() {
    const [screen, layouts, cat, device] = await Promise.all([
      api('GET', '/api/screen'), api('GET', '/api/layouts'), catalog.get(), api('GET', '/api/device'),
    ]);
    st.layouts = layouts;
    st.cat = cat;
    st.device = device;
    adoptServer(screen, true);
  }

  // Takes the dashboard's display.json. With a draft from before a reload, keeps the draft.
  function adoptServer(screen, first) {
    const stored = first ? loadDraft(DRAFT_KEY) : null;
    const prevBase = st.base;
    st.gen = screen.gen;
    st.base = screen.config;
    if (stored && stored.draft && !sameConfig(stored.draft, stored.base)) {
      st.draft = stored.draft;
      st.selected = stored.selected || 0;
      if (!sameIgnoringPage(stored.base, screen.config)) st.conflict = 'changed';
      else if (stored.draft.activePage === stored.base.activePage) st.draft.activePage = screen.config.activePage;
    } else if (!st.draft || !dirtyAgainst(prevBase)) {
      st.draft = clone(screen.config);
    } else if (sameIgnoringPage(prevBase, screen.config)) {
      // Only the shown page changed (knob, Live page): follow it unless the draft changed it.
      if (st.draft.activePage === prevBase.activePage) st.draft.activePage = screen.config.activePage;
    } else {
      st.conflict = 'changed';
    }
    st.selected = Math.min(st.selected, st.draft.pages.length - 1);
    if (screen.warnings && screen.warnings.length && first) {
      toast(`The dashboard noted: ${screen.warnings.join(' ')}`, 'info', 6000);
    }
  }

  function dirtyAgainst(base) {
    return base && st.draft && !sameConfig(st.draft, base);
  }

  function sameIgnoringPage(a, b) {
    if (!a || !b) return false;
    return canonical({ ...a, activePage: 0 }) === canonical({ ...b, activePage: 0 });
  }

  async function loadSignals() {
    if (!st.signals) st.signals = await loadProfileSignals(st.cat);
    return st.signals;
  }

  // ---- edits -------------------------------------------------------------------------

  // After every edit: keep the draft, update the save bar and redraw what changed, with the
  // control that was used where it was on the screen.
  function changed({
    pages = true, editor = true, values = false, look = false, shift = false, startup = false,
  } = {}) {
    saveDraft(DRAFT_KEY, { base: st.base, draft: st.draft, selected: st.selected });
    keepPlace(() => {
      if (pages) renderPages();
      if (editor) renderEditor();
      if (values) renderValues();
      if (shift) renderShift();
      if (startup) renderStartup();
      // Pages added, moved or removed: the page backgrounds follow.
      if (look || backgroundsKey() !== lookFor) renderLook();
    });
    renderSaveBar();
    schedulePreview();
  }

  // Redraws with `fn` and scrolls back so the control just used (or its part of the page,
  // marked with data-keep, or its card) stays where it was: nothing jumps away under the finger.
  let touched = null;
  view.addEventListener('pointerdown', (e) => { touched = e.target; }, true);
  view.addEventListener('keydown', (e) => { touched = e.target; }, true);
  function keepPlace(fn) {
    const from = touched && touched.isConnected && view.contains(touched) ? touched : null;
    const mark = from && from.closest('[data-keep]');
    const card = from && from.closest('.card');
    if (!mark && !card) {
      fn();
      return;
    }
    const markTop = mark ? mark.getBoundingClientRect().top : 0;
    const cardTop = card ? card.getBoundingClientRect().top : 0;
    fn();
    let dy = 0;
    const again = mark && view.querySelector(`[data-keep="${mark.dataset.keep}"]`);
    if (again) dy = again.getBoundingClientRect().top - markTop;
    else if (card && card.isConnected) dy = card.getBoundingClientRect().top - cardTop;
    if (Math.abs(dy) >= 1) window.scrollBy(0, dy);
  }

  const schedulePreview = debounce(async () => {
    const index = st.selected;
    try {
      const p = await api('POST', `/api/preview?page=${index}`, JSON.stringify(st.draft));
      if (index !== st.selected) return;
      st.preview = p;
    } catch (e) {
      st.preview = { error: e.message };
    }
    keepPlace(renderEditor);
  }, 250);

  async function save(activePage) {
    if (st.saving) return;
    st.saving = true;
    renderSaveBar();
    const body = clone(st.draft);
    if (activePage !== undefined) body.activePage = activePage;
    try {
      const res = await api('PUT', '/api/screen', JSON.stringify(body));
      const screen = await api('GET', '/api/screen');
      st.base = screen.config;
      st.gen = screen.gen;
      st.draft = clone(screen.config);
      st.conflict = null;
      clearDraft(DRAFT_KEY);
      const notes = (res.warnings || []).filter(Boolean);
      toast(notes.length ? `Saved. Note: ${notes.join(' ')}` : 'Saved. The screen shows it now.', 'ok', notes.length ? 7000 : 3000);
    } catch (e) {
      toast(`Not saved: ${e.message}`, 'bad', 6000);
    } finally {
      st.saving = false;
      renderAll();
      schedulePreview();
    }
  }

  async function discard() {
    const ok = await ask({ title: 'Discard your changes?', body: 'The screen keeps the settings it has now.', ok: 'Discard', danger: true });
    if (!ok) return;
    st.draft = clone(st.base);
    st.conflict = null;
    clearDraft(DRAFT_KEY);
    st.selected = Math.min(st.selected, st.draft.pages.length - 1);
    renderAll();
    schedulePreview();
  }

  async function showOnScreen(index) {
    if (!dirty()) {
      try {
        await api('POST', '/api/page', { index });
        toast(`Page ${index + 1} is on the screen now.`, 'ok');
      } catch (e) {
        toast(e.message, 'bad');
      }
      await followServer();
      return;
    }
    const ok = await ask({ title: 'Save and show this page?', body: 'You have unsaved changes. They are saved first, then the screen shows this page.', ok: 'Save and show' });
    if (ok) await save(index);
  }

  // Reads the screen settings again and follows them: a page shown from here, the knob,
  // another phone. Live messages say when something changed; the page also asks after its
  // own page switch and when it comes back into view, so it stays right without them.
  let checking = false;
  async function followServer(pg) {
    if (st.gen === null || checking || st.saving) return;
    checking = true;
    try {
      if (st.cat && pg !== undefined && pg !== st.cat.pg) st.cat = await catalog.get(true);
      const screen = await api('GET', '/api/screen');
      if (screen.gen === st.gen) return;
      const before = canonical(st.draft);
      adoptServer(screen, false);
      renderAll();
      if (canonical(st.draft) !== before) schedulePreview();
    } catch (e) {
      // try again next time
    } finally {
      checking = false;
    }
  }

  // ---- rendering ---------------------------------------------------------------------

  // What a value's dial looks like: its scale, the zones of its alerts and the needle colour.
  // `own`: an item's own look; otherwise the default look of the Display tab.
  function gaugeLook(key, own) {
    const scale = gaugeScale(key, st.draft, st.cat);
    const v = st.draft.values.find((x) => x.key === key);
    return {
      scale, zones: gaugeZones(v && v.alerts, scale), theme: { ...DEFAULT_THEME, ...(st.draft.theme || {}) },
      look: own || st.draft.gaugeLook || DEFAULT_LOOK,
    };
  }

  // "2 gauges", for the page list.
  function styleSummary(page) {
    const lay = layoutById(page.layout);
    const n = (lay ? lay.slots : []).filter((_, i) => hasDial(slotStyle(page, i))).length;
    return n ? ` · ${n} gauge${n === 1 ? '' : 's'}` : '';
  }

  function layoutById(id) {
    return st.layouts?.layouts.find((l) => l.id === id) || null;
  }

  function layoutName(id) {
    if (id === CUSTOM_ID) return 'Your own';
    return layoutById(id)?.name || id;
  }

  function screenInfo() {
    return st.layouts?.screen || { w: 466, h: 466, round: true };
  }

  // The background of page `index` behind its preview: colour, picture or GIF and the animal,
  // which looks for room between the `occupied` rectangles (screen pixels).
  function backdrop(index, occupied) {
    let view = backdrops.get(index);
    if (!view) {
      view = createBackgroundView();
      backdrops.set(index, view);
    }
    if (occupied) view.occupied = occupied;
    else occupied = view.occupied || [];
    const page = st.draft && st.draft.pages[index];
    const b = normalizeBackground(page && page.background);
    view.set({
      screen: screenInfo(), background: page && page.background, occupied,
      theme: { ...DEFAULT_THEME, ...((st.draft && st.draft.theme) || {}) }, version: bgVersions.get(b.file) || 0,
    });
    if (bgView && st.bgPage === index) setBgView();  // the animal there finds room between the same values
    return view.el;
  }

  // Where a fixed layout's preview has something.
  function occupiedOf(pv) {
    const out = [];
    for (const s of (pv && pv.slots) || []) if (s.key && s.rect) out.push(s.rect);
    if (pv && pv.status) out.push(pv.status);
    return out;
  }

  function customEditor(page) {
    if (!editor) {
      editor = createLayoutEditor({
        screen: screenInfo(),
        toast,
        onChange: () => changed({ pages: true, editor: false }),
        describe: (key) => valueDisplay(key, st.draft, st.cat),
        gauge: (key, own) => gaugeLook(key, own),
        backdrop: (occupied) => backdrop(st.selected, occupied),
        defaultLook: () => st.draft.gaugeLook || DEFAULT_LOOK,
        setDefaultLook: (look) => {
          const stored = storedLook(look);
          if (stored) st.draft.gaugeLook = stored;
          else delete st.draft.gaugeLook;
        },
        values: () => st.draft.values.filter((v) => v.enabled !== false)
          .map((v) => ({ key: v.key, label: valueDisplay(v.key, st.draft, st.cat).label })),
        clockStatus: () => api('GET', '/api/time'),
        shiftLights: () => (normalizeShiftLight(st.draft.shiftLight).enabled ? shiftLightDots(screenInfo()) : null),
      });
    }
    editor.setCustom(page.custom, editorFor !== page.custom);
    editorFor = page.custom;
    return editor.el;
  }

  // Switches a page to its own layout. The first time, it starts as a copy of the layout
  // the page has now.
  async function useCustom(page, index) {
    if (!page.custom || !Array.isArray(page.custom.items)) {
      let pv = null;
      try {
        pv = await api('POST', `/api/preview?page=${index}`, JSON.stringify(st.draft));
      } catch {
        // starts empty
      }
      page.custom = pv && pv.slots ? fromPreview(pv, page, screenInfo()) : emptyCustom(screenInfo());
    }
    switchLayout(page, CUSTOM_ID);
    st.preview = null;
    changed();
  }

  function customCard(page, index) {
    const sc = screenInfo();
    const on = page.layout === CUSTOM_ID;
    const pic = svg('svg', { class: 'preview', viewBox: `0 0 ${sc.w} ${sc.h}`, 'aria-hidden': 'true' },
      sc.round ? svg('circle', { class: 'screen', cx: sc.w / 2, cy: sc.h / 2, r: Math.min(sc.w, sc.h) / 2 - 2 })
        : svg('rect', { class: 'screen', x: 2, y: 2, width: sc.w - 4, height: sc.h - 4, rx: 12 }),
      svg('rect', { class: 'slot big', x: sc.w * 0.2, y: sc.h * 0.17, width: sc.w * 0.46, height: sc.h * 0.3 }),
      svg('rect', { class: 'slot', x: sc.w * 0.54, y: sc.h * 0.38, width: sc.w * 0.26, height: sc.h * 0.18 }),
      svg('rect', { class: 'slot', x: sc.w * 0.22, y: sc.h * 0.6, width: sc.w * 0.3, height: sc.h * 0.16 }),
      svg('path', { class: 'drag-arrow', d: `M${sc.w * 0.62} ${sc.h * 0.7} l${sc.w * 0.12} ${sc.h * 0.06} m0 0 l-${sc.w * 0.05} 0 m${sc.w * 0.05} 0 l-${sc.w * 0.02} -${sc.h * 0.045}` }));
    return h('button', {
      class: `layout-card${on ? ' on' : ''}`, 'aria-pressed': String(on),
      onclick: () => { if (!on) useCustom(page, index); },
    }, pic, h('div', { class: 'name' }, 'Your own'), h('div', { class: 'desc' }, 'Drag values in and out and make them bigger or smaller.'));
  }

  function renderAll() {
    renderConflict();
    renderPages();
    renderEditor();
    renderValues();
    renderShift();
    renderStartup();
    renderLook();
    renderScreen();
    renderSaveBar();
  }

  function renderConflict() {
    if (!st.conflict) {
      replace(conflictHost);
      return;
    }
    replace(conflictHost, h('div', { class: 'banner banner-warn', style: { margin: '0 0 14px' } },
      'The screen settings were changed somewhere else (another phone or the serial console) while you were editing.',
      h('div', { class: 'row' },
        h('button', { class: 'small', onclick: async () => {
          const screen = await api('GET', '/api/screen');
          st.base = screen.config;
          st.gen = screen.gen;
          st.draft = clone(screen.config);
          st.conflict = null;
          clearDraft(DRAFT_KEY);
          renderAll();
          schedulePreview();
        } }, 'Use theirs'),
        h('button', { class: 'small', onclick: async () => {
          const screen = await api('GET', '/api/screen');
          st.base = screen.config;  // saving now overwrites theirs with yours
          st.gen = screen.gen;
          st.conflict = null;
          changed({ values: true, look: true });
          renderConflict();
        } }, 'Keep mine'))));
  }

  function renderPages() {
    const d = st.draft;
    const items = d.pages.map((p, i) => {
      const lay = layoutById(p.layout);
      const fits = !lay || lay.fits;
      return h('div', { class: 'item', style: i === st.selected ? { background: 'var(--surface-2)' } : null },
        h('div', { class: 'row' },
          h('button', {
            class: 'ghost grow', style: { textAlign: 'left', padding: '0' },
            'aria-pressed': String(i === st.selected),
            onclick: () => { st.selected = i; st.bgPage = i; st.preview = null; changed({ pages: true, editor: true, look: true }); },
          },
          h('div', { class: 'title', style: { color: 'var(--text)' } }, `Page ${i + 1}`,
            i === d.activePage ? h('span', { class: 'badge on' }, dirty() ? 'On screen after saving' : 'On screen') : null,
            fits ? null : h('span', { class: 'badge warn' }, 'Does not fit')),
          h('div', { class: 'sub' }, layoutName(p.layout),
            p.layout === CUSTOM_ID ? ` · ${itemSummary(p.custom || { items: [] })}`
              : `${p.assign === 'auto' ? ' · values chosen automatically' : ' · values chosen by hand'}${styleSummary(p)}`)),
          h('button', { class: 'icon small', 'aria-label': `Move page ${i + 1} up`, disabled: i === 0, onclick: () => { movePage(d, i, -1); if (st.selected === i) st.selected--; else if (st.selected === i - 1) st.selected++; changed(); } }, '↑'),
          h('button', { class: 'icon small', 'aria-label': `Move page ${i + 1} down`, disabled: i === d.pages.length - 1, onclick: () => { movePage(d, i, 1); if (st.selected === i) st.selected++; else if (st.selected === i + 1) st.selected--; changed(); } }, '↓')));
    });
    replace(pagesHost,
      h('div', { class: 'row between' }, h('h2', null, 'Pages'),
        h('span', { class: 'small muted' }, `${d.pages.length} of ${MAX_PAGES}`)),
      h('p', { class: 'small muted' }, 'The screen shows one page at a time: the one marked On screen. Tap a page to edit it; Show on screen puts it on the screen. The Live tab and the knob change the page too.'),
      h('div', { class: 'list' }, items),
      h('div', { class: 'row', style: { marginTop: '12px' } },
        h('button', {
          disabled: d.pages.length >= MAX_PAGES,
          onclick: () => {
            const first = st.layouts?.layouts.find((l) => l.fits);
            addPage(d, first ? first.id : d.pages[0].layout);
            st.selected = d.pages.length - 1;
            st.preview = null;
            changed();
          },
        }, '+ Add page')));
  }

  function renderEditor() {
    // Not in the middle of a drag: that would take the screen away from under the finger.
    if (editor && editor.dragging()) {
      editor.whenIdle(renderEditor);
      return;
    }
    const d = st.draft;
    const i = st.selected;
    const page = d.pages[i];
    if (!page) {
      replace(editorHost);
      return;
    }
    if (page.layout === CUSTOM_ID) {
      renderCustomEditor(page, i);
      return;
    }
    const lay = layoutById(page.layout);
    const pv = st.preview;
    const slotCount = lay ? lay.slots.length : 0;
    const currentKeys = (pv && pv.slots ? pv.slots.map((s) => s.key || '') : []);

    const parts = [
      pageHeader(page, i),
      h('div', { class: 'page-preview screen-stack' }, backdrop(i, occupiedOf(pv)), previewSvg(pv, lay)),
    ];
    if (pv && pv.error) parts.push(h('p', { class: 'small muted' }, `Preview not available: ${pv.error}`));
    if (pv && pv.fallback) {
      parts.push(h('div', { class: 'banner banner-warn', style: { margin: '10px 0' } },
        `This layout does not fit the screen; the dashboard shows ${layoutName(pv.layout)} instead.`));
    }

    parts.push(...layoutChoice(page, i));

    // Value assignment
    parts.push(h('h3', null, 'Values on this page'));
    const auto = page.assign === 'auto';
    parts.push(switchRow('Choose automatically', auto, (on) => {
      setAuto(page, on, currentKeys.length ? currentKeys : new Array(slotCount).fill(''));
      changed();
    }, 'Fills the places in the order of the value list, each with the value it suits best.'));
    if (lay) {
      parts.push(h('div', { class: 'field' }, h('span', null, 'Show values as'),
        segmented(PAGE_STYLES, commonStyle(page, slotCount), (style) => { setAllStyles(page, style, slotCount); changed(); }),
        h('div', { class: 'small muted', style: { marginTop: '4px' } },
          'Numbers as before, analog gauges with a needle, or gauges with the number in them. Each place below can have its own. The gauges have the default look: on a "Your own" page you choose a design and colours for each gauge, and "Make this the default look" there sets it for these.')));
      const options = d.values.filter((v) => v.enabled !== false).map((v) => ({ key: v.key, label: valueDisplay(v.key, d, st.cat).label }));
      lay.slots.forEach((slot, s) => {
        const key = auto ? (currentKeys[s] || '') : ((page.assign || [])[s] || '');
        const sel = h('select', {
          class: 'grow', disabled: auto, 'aria-label': `Value of ${slotLabel(slot.name, slot.kind)}`,
          onchange: () => { setSlot(page, s, sel.value, slotCount, currentKeys); changed(); },
        },
        h('option', { value: '' }, '(empty)'),
        options.map((o) => h('option', { value: o.key, selected: o.key === key }, o.label)),
        key && !options.some((o) => o.key === key)
          ? h('option', { value: key, selected: true }, `${valueDisplay(key, d, st.cat).label} (off in the value list)`) : null);
        const cur = slotStyle(page, s);
        const styleSel = h('select', {
          class: 'style-select', 'aria-label': `How ${slotLabel(slot.name, slot.kind)} shows its value`,
          onchange: () => { setSlotStyle(page, s, styleSel.value); changed(); },
        }, STYLES.map((o) => h('option', { value: o.value, selected: o.value === cur }, o.label)));
        parts.push(h('div', { class: 'field' }, h('span', null, slotLabel(slot.name, slot.kind)),
          h('div', { class: 'row slot-row' }, sel, styleSel)));
      });
    }

    // Layout settings
    if (lay && lay.settings.length) {
      parts.push(h('h3', null, 'Layout settings'));
      for (const s of lay.settings) {
        const cur = page.settings && page.settings[s.key] !== undefined ? page.settings[s.key] : s.default;
        if (s.type === 'bool') {
          const gaugeNote = s.key === 'bigBar' && hasDial(slotStyle(page, 0)) ? 'Only when the main value shows a number, not a gauge.' : undefined;
          parts.push(switchRow(s.label, !!cur, (on) => { page.settings = { ...page.settings, [s.key]: on }; changed(); }, gaugeNote));
        } else {
          const input = h('input', {
            type: 'number', inputMode: s.type === 'int' ? 'numeric' : 'decimal', value: String(cur), min: s.min, max: s.max,
            step: s.type === 'int' ? 1 : 0.1,
            onchange: () => {
              let v = Number(input.value);
              if (!Number.isFinite(v)) v = s.default;
              v = Math.max(s.min, Math.min(s.max, s.type === 'int' ? Math.round(v) : v));
              page.settings = { ...page.settings, [s.key]: v };
              changed();
            },
          });
          parts.push(field(`${s.label} (${s.min} to ${s.max})`, input));
        }
      }
    }
    replace(editorHost, h('div', { class: 'stack' }, parts));
  }

  function pageHeader(page, i) {
    const d = st.draft;
    return h('div', { class: 'row between' },
      h('h2', null, `Page ${i + 1}`),
      h('div', { class: 'row' },
        i === d.activePage && !dirty()
          ? h('button', { class: 'small', disabled: true, title: 'The screen shows this page now' }, 'On screen now')
          : h('button', { class: 'small', onclick: () => showOnScreen(i) }, 'Show on screen'),
        h('button', {
          class: 'small danger', disabled: d.pages.length <= 1,
          onclick: async () => {
            if (!(await ask({ title: `Delete page ${i + 1}?`, body: 'Its layout and value choices are removed when you save.', ok: 'Delete', danger: true }))) return;
            removePage(d, i);
            st.selected = Math.min(i, d.pages.length - 1);
            st.preview = null;
            changed();
          },
        }, 'Delete')));
  }

  function layoutChoice(page, i) {
    const fitting = (st.layouts?.layouts || []).filter((l) => l.fits || l.id === page.layout);
    return [
      h('h3', null, 'Layout'),
      h('div', { class: 'layouts' }, fitting.map((l) => h('button', {
        class: `layout-card${l.id === page.layout ? ' on' : ''}`, 'aria-pressed': String(l.id === page.layout),
        onclick: () => {
          if (l.id === page.layout) return;
          switchLayout(page, l.id);
          st.preview = null;
          changed();
        },
      }, layoutSvg(l), h('div', { class: 'name' }, l.name), h('div', { class: 'desc' }, l.description))),
      customCard(page, i)),
      h('p', { class: 'small muted' }, 'Each layout remembers its own value choices and settings on this page, so switching back brings them back.'),
    ];
  }

  function renderCustomEditor(page, i) {
    replace(editorHost, h('div', { class: 'stack' },
      pageHeader(page, i),
      customEditor(page),
      ...layoutChoice(page, i)));
  }

  function screenShape(w, hgt, round) {
    return round
      ? svg('circle', { class: 'screen', cx: w / 2, cy: hgt / 2, r: Math.min(w, hgt) / 2 - 2 })
      : svg('rect', { class: 'screen', x: 2, y: 2, width: w - 4, height: hgt - 4, rx: 12 });
  }

  function previewSvg(pv, lay) {
    const sc = (pv && pv.screen) || st.layouts?.screen || { w: 466, h: 466, round: true };
    const kids = [screenShape(sc.w, sc.h, sc.round)];
    if (pv && pv.status) kids.push(svg('rect', { class: 'status', x: pv.status.x, y: pv.status.y, width: pv.status.w, height: pv.status.h }));
    const dots = (pv && pv.shiftLights) || [];
    for (const s of (pv && pv.slots) || []) {
      if (!s.rect) continue;
      const r = s.rect;
      const dial = s.key && hasDial(s.style) ? gaugeFor(s, r) : null;
      const cls = `slot${s.kind === 'big' ? ' big' : ''}${s.key ? '' : ' empty'}${s.key && !s.available ? ' missing' : ''}${dial ? ' dial' : ''}`;
      kids.push(svg('rect', { class: cls, x: r.x + 2, y: r.y + 2, width: Math.max(0, r.w - 4), height: Math.max(0, r.h - 4) }));
      const size = Math.max(14, Math.min(s.kind === 'big' ? 44 : 26, r.h / 3, r.w / 7));
      if (dial) {
        kids.push(dial);
      } else if (s.key) {
        kids.push(svg('text', { x: r.x + r.w / 2, y: r.y + r.h / 2 - (s.unit ? size * 0.35 : 0), style: `font-size:${size}px` }, s.label));
        if (s.unit) kids.push(svg('text', { class: 'unit', x: r.x + r.w / 2, y: r.y + r.h / 2 + size * 0.75, style: `font-size:${size * 0.75}px` }, s.unit));
      }
    }
    for (const d of dots) kids.push(svg('circle', { class: 'shift-dot', cx: d.x, cy: d.y, r: d.r, fill: d.color }));
    if (!pv && lay) kids.push(svg('text', { x: sc.w / 2, y: sc.h / 2, class: 'unit' }, 'Loading preview…'));
    return svg('svg', { class: 'preview', viewBox: `0 0 ${sc.w} ${sc.h}`, role: 'img', 'aria-label': 'Preview of the page' }, kids);
  }

  // A slot's dial in the preview, or null when it is too small for one (the screen then
  // shows the number).
  function gaugeFor(s, r) {
    const look = gaugeLook(s.key);
    const disp = valueDisplay(s.key, st.draft, st.cat);
    return gaugeSvg(r, { style: s.style, ...look, label: s.label, unit: s.unit, decimals: disp.decimals });
  }

  function layoutSvg(l) {
    const sc = st.layouts?.screen || { w: 466, h: 466, round: true };
    const kids = [screenShape(sc.w, sc.h, sc.round)];
    (l.preview || []).forEach((r, i) => {
      if (!r || !r.w) return;
      const big = l.slots[i] && l.slots[i].kind === 'big';
      kids.push(svg('rect', { class: `slot${big ? ' big' : ''}`, x: r.x + 4, y: r.y + 4, width: Math.max(0, r.w - 8), height: Math.max(0, r.h - 8) }));
    });
    return svg('svg', { class: 'preview', viewBox: `0 0 ${sc.w} ${sc.h}`, 'aria-hidden': 'true' }, kids);
  }

  function renderValues() {
    const d = st.draft;
    const open = valuesHost.open;
    const rows = d.values.map((v, i) => {
      const disp = valueDisplay(v.key, d, st.cat);
      const on = v.enabled !== false;
      const title = h('div', { class: 'title' }, disp.label, disp.available ? null : h('span', { class: 'badge warn' }, 'No data'));
      const item = h('div', { class: `item${on ? '' : ' off'}` });
      const toggle = h('input', {
        type: 'checkbox', role: 'switch', checked: on, 'aria-label': `Show ${disp.label}`,
        onchange: () => { setValueEnabled(d, i, toggle.checked); changed({ values: true }); },
      });
      const head = h('div', { class: 'row' },
        h('button', {
          class: 'ghost grow', style: { textAlign: 'left', padding: '0' }, 'aria-expanded': String(st.openValue === v.key),
          onclick: () => { st.openValue = st.openValue === v.key ? null : v.key; renderValues(); },
        }, title, h('div', { class: 'sub' }, `${v.key}${disp.unit ? ` · ${disp.unit}` : ''} · ${disp.decimals} decimals`),
        v.alerts && v.alerts.length ? h('div', { class: 'sub', style: { color: 'var(--warn)' } }, `Alerts: ${alertSummary(v.alerts)}`) : null),
        h('label', { class: 'switch' }, toggle));
      item.append(head);
      if (st.openValue === v.key) {
        const base = valueDisplay(v.key, { values: [] }, st.cat);
        const label = h('input', { type: 'text', value: v.label || '', placeholder: base.label, maxLength: 24,
          oninput: () => { setValueOverride(d, i, 'label', label.value); title.firstChild.textContent = label.value || base.label; changed({ pages: false, editor: false }); } });
        const unit = h('input', { type: 'text', value: v.unit || '', placeholder: base.unit || '(none)', maxLength: 12,
          oninput: () => { setValueOverride(d, i, 'unit', unit.value); changed({ pages: false, editor: false }); } });
        const dec = h('input', { type: 'number', inputMode: 'numeric', min: 0, max: 6, step: 1, value: Number.isFinite(v.decimals) ? String(v.decimals) : '', placeholder: String(base.decimals),
          oninput: () => { setValueOverride(d, i, 'decimals', dec.value); changed({ pages: false, editor: false }); } });
        const scale = gaugeScale(v.key, { values: [] }, st.cat);
        const scaleNote = h('div', { class: 'small muted', style: { marginTop: '4px' } });
        const showScaleNote = () => {
          const lo = Number.isFinite(v.gaugeMin) ? v.gaugeMin : scale.min;
          const hi = Number.isFinite(v.gaugeMax) ? v.gaugeMax : scale.max;
          scaleNote.textContent = lo < hi
            ? 'For the gauges of this value. Empty: the usual range. Its alert limits colour the scale.'
            : 'The end must be above the start; until then the gauge uses the usual range.';
          scaleNote.classList.toggle('warn-text', !(lo < hi));
        };
        const gaugeEnd = (fieldName, base) => h('input', {
          type: 'text', inputMode: 'decimal', value: Number.isFinite(v[fieldName]) ? String(v[fieldName]) : '', placeholder: String(base),
          oninput: (e) => { setValueOverride(d, i, fieldName, e.target.value); showScaleNote(); changed({ pages: false, editor: true }); },
        });
        showScaleNote();
        item.append(h('div', { class: 'edit stack' },
          field('Label', label, 'Empty: the name from the profile.'),
          field('Unit', unit),
          field('Decimals', dec),
          h('div', null, h('div', { class: 'grid2' },
            field('Gauge from', gaugeEnd('gaugeMin', scale.min)), field('Gauge to', gaugeEnd('gaugeMax', scale.max))), scaleNote),
          alertsEditor(i, disp.unit),
          h('div', { class: 'row' },
            h('button', { class: 'small', disabled: i === 0, onclick: () => { moveItem(d.values, i, -1); changed({ values: true }); } }, '↑ Earlier'),
            h('button', { class: 'small', disabled: i === d.values.length - 1, onclick: () => { moveItem(d.values, i, 1); changed({ values: true }); } }, '↓ Later'),
            h('span', { class: 'grow' }),
            h('button', { class: 'small danger', onclick: () => { removeValue(d, i); st.openValue = null; changed({ values: true }); } }, 'Remove'))));
      }
      return item;
    });

    const addSel = h('select', { 'aria-label': 'Value to add' }, h('option', { value: '' }, 'Add a value…'));
    const fillAdd = () => {
      const list = addableValues(d, st.cat, st.signals);
      replace(addSel, h('option', { value: '' }, 'Add a value…'));
      const groups = new Map();
      for (const a of list) {
        if (!groups.has(a.group)) groups.set(a.group, []);
        groups.get(a.group).push(a);
      }
      for (const [g, items] of groups) {
        addSel.append(h('optgroup', { label: g }, items.map((a) => h('option', { value: a.key }, a.label))));
      }
      if (!st.signals) addSel.append(h('option', { value: '__signals' }, 'Show all signals of the profile…'));
    };
    fillAdd();
    addSel.addEventListener('change', async () => {
      const key = addSel.value;
      if (!key) return;
      if (key === '__signals') {
        await loadSignals();
        fillAdd();
        addSel.focus();
        return;
      }
      const i = addValue(d, key);
      st.openValue = d.values[i].key;
      changed({ values: true });
    });

    replace(valuesHost,
      h('summary', null, `Values (${d.values.filter((v) => v.enabled !== false).length} on)`),
      h('p', { class: 'small muted' }, 'The order counts: pages that choose automatically take values from the top. A value that is off is never shown. A value from the DBC starts to show after saving.'),
      h('div', { class: 'list' }, rows),
      h('div', { style: { marginTop: '12px' } }, addSel));
    valuesHost.open = open;
  }

  // Alert rules of value `i`: above/below a limit, how it shows, which colour.
  function alertsEditor(i, unit) {
    const d = st.draft;
    const box = h('div', { class: 'stack' });
    const edited = () => changed({ pages: false, editor: false });
    // Bit names from the DBC (signals.json), for bit masks such as EPS_Ev_Msk.
    const entry = st.cat?.values?.find((c) => c.key === d.values[i]?.key);
    let names = {};
    if (entry && entry.signal) {
      if (st.signals) names = bitNames(findSignalDef(st.signals, entry));
      else loadSignals().then(() => { names = bitNames(findSignalDef(st.signals, entry)); draw(); });
    }
    const draw = () => {
      const v = d.values[i];
      const list = (v && v.alerts) || [];
      const hasNames = Object.keys(names).length > 0;
      replace(box,
        h('h3', null, 'Alerts'),
        list.length ? null : h('p', { class: 'small muted' }, hasNames
          ? 'Colour the number, colour the background, or flash the whole screen when one of these bits is on, or when the value is too high or too low.'
          : 'Colour the number, colour the background, or flash the whole screen when this value is too high or too low.'),
        list.map((a, j) => {
          const when = h('select', {
            'aria-label': 'When',
            onchange: () => {
              setAlert(d, i, j, 'when', when.value);
              // A bit with a name from the DBC: that name is a good alert text.
              if (when.value === 'bit' && !a.text && names[0]) setAlert(d, i, j, 'text', names[0]);
              edited();
              draw();
            },
          },
          h('option', { value: 'above', selected: a.when === 'above' || !a.when }, 'Above'),
          h('option', { value: 'below', selected: a.when === 'below' }, 'Below'),
          h('option', { value: 'bit', selected: a.when === 'bit' }, 'Bit is on'));
          const textInput = h('input', {
            type: 'text', value: a.text || '', maxLength: MAX_ALERT_TEXT, placeholder: 'Text on the screen (optional)',
            'aria-label': 'Text on the screen', autocapitalize: 'characters',
            oninput: () => { setAlert(d, i, j, 'text', textInput.value); edited(); },
          });
          let target;
          if (a.when === 'bit') {
            target = hasNames
              ? h('select', {
                'aria-label': 'Bit',
                onchange: () => {
                  const old = names[a.bit];
                  setAlert(d, i, j, 'bit', target.value);
                  if (!a.text || a.text === old) { setAlert(d, i, j, 'text', names[a.bit] || ''); textInput.value = a.text || ''; }
                  edited();
                },
              }, Array.from({ length: 32 }, (_, b) => b).filter((b) => names[b] || b === a.bit)
                .map((b) => h('option', { value: String(b), selected: b === a.bit }, names[b] ? `${b}: ${names[b]}` : `Bit ${b}`)))
              : h('input', {
                type: 'number', min: 0, max: 31, step: 1, value: String(a.bit ?? 0), 'aria-label': 'Bit number (0 to 31)',
                oninput: () => { const ok = setAlert(d, i, j, 'bit', target.value); target.style.outline = ok ? '' : '2px solid var(--danger)'; if (ok) edited(); },
              });
          }
          const limit = a.when === 'bit' ? null : h('input', {
            type: 'number', step: 'any', value: String(a.limit), 'aria-label': 'Limit',
            oninput: () => {
              const ok = setAlert(d, i, j, 'limit', limit.value);
              limit.style.outline = ok ? '' : '2px solid var(--danger)';
              if (ok) edited();
            },
          });
          const style = h('select', { 'aria-label': 'How it shows', onchange: () => { setAlert(d, i, j, 'style', style.value); edited(); } },
            ALERT_STYLES.map((s) => h('option', { value: s.value, selected: s.value === a.style }, s.label)));
          const color = h('input', { type: 'color', value: (a.color || '#FF0000').toLowerCase(), 'aria-label': 'Alert colour',
            oninput: () => { setAlert(d, i, j, 'color', color.value); edited(); } });
          return h('div', { class: 'alert-rule' },
            a.when === 'bit'
              ? [h('div', { class: 'row' }, when), h('div', { class: 'row' }, target)]  // bit names need the width
              : h('div', { class: 'row' }, when, limit, unit ? h('span', { class: 'muted' }, unit) : null),
            h('div', { class: 'row' }, style),
            h('div', { class: 'row' }, textInput),
            h('div', { class: 'row' }, color, h('span', { class: 'grow small muted' }, 'Colour'),
              h('button', { class: 'small danger', 'aria-label': 'Remove this alert', onclick: () => { removeAlert(d, i, j); edited(); draw(); } }, 'Remove')));
        }),
        list.length < MAX_ALERTS ? h('div', { class: 'row' }, h('button', { class: 'small', onclick: () => { addAlert(d, i); edited(); draw(); } }, '+ Add alert')) : null,
        list.length ? h('p', { class: 'small muted' }, 'Works on every page, whichever page is shown. An alert stays on for a second after the value is back, so it does not flicker; missing data never alerts. When several alerts are on, the strongest wins: flash, then background, then number. A click on the knob (or the middle button on the Live tab) stops the flashing until the alert is over. The text replaces the label while the alert is on.') : null,
        v && v.enabled === false && list.length ? h('p', { class: 'small', style: { color: 'var(--warn)' } }, 'This value is off, so its alerts are off too.') : null);
    };
    draw();
    return box;
  }

  // The shift lights: on or off, and the RPM to shift at; the rest follows from that.
  function renderShift() {
    const d = st.draft;
    const open = shiftHost.open;
    const cur = normalizeShiftLight(d.shiftLight);
    const set = (next) => {
      d.shiftLight = { ...cur, ...next };
      changed({ pages: false, editor: true, shift: true });
    };
    const rpmChannel = (st.cat?.channels || []).find((c) => c.id === 'rpm');
    const noRpm = cur.enabled && rpmChannel && !rpmChannel.mapped;
    const input = h('input', {
      type: 'number', inputMode: 'numeric', min: RPM_MIN, max: RPM_MAX, step: 50, value: String(cur.rpm),
      'aria-label': 'Shift at (RPM)',
      onchange: () => {
        let v = Math.round(Number(input.value));
        if (!Number.isFinite(v) || input.value === '') v = RPM_DEFAULT;
        set({ rpm: Math.max(RPM_MIN, Math.min(RPM_MAX, v)) });
      },
    });
    replace(shiftHost,
      h('summary', null, `Shift lights${cur.enabled ? `: shift at ${cur.rpm} rpm` : ''}`),
      h('div', { class: 'stack' },
        switchRow('Shift lights', cur.enabled, (on) => set({ enabled: on }),
          'Eleven dots along the top edge of the screen, on every page. They come on from the outside in as the RPM rises, and all of them flash when it is time to shift.'),
        cur.enabled ? field(`Shift at (${RPM_MIN} to ${RPM_MAX} rpm)`, input) : null,
        cur.enabled ? shiftLegend(cur.rpm) : null,
        noRpm ? h('div', { class: 'banner banner-warn' }, 'The active profile has no RPM, so the shift lights stay off.') : null,
        cur.enabled ? h('p', { class: 'small muted' }, 'A light that is off shows nothing, so the dots only cover what is under them while they are on. Try them with Demo on the Live tab.') : null));
    shiftHost.open = open;
  }

  // The startup screen: which animation (or none) and for how long, with a moving preview of
  // what the dashboard plays. "Your own" converts a picture or GIF here and uploads it.
  const startupAnims = new Map();  // name -> decoded animation (built-in animals; "custom" as stored)
  const startupLoads = new Map();  // name -> the request for it
  let ownUpload = null;            // a chosen picture: { name, source, fit, built, error, busy, progress }
  function renderStartup() {
    const d = st.draft;
    const open = startupHost.open;
    const cur = normalizeStartup(d.startup);
    const set = (next) => {
      d.startup = { ...cur, ...next };
      changed({ pages: false, editor: false, startup: true });
    };
    const on = cur.animation !== 'off';
    const choices = [...ANIMALS, { value: 'custom', label: 'Your own' }];
    const chosen = choices.find((a) => a.value === cur.animation);
    const seconds = h('input', {
      type: 'range', min: SECONDS_MIN, max: SECONDS_MAX, step: 1, value: String(cur.seconds),
      'aria-label': 'How long, in seconds',
      onchange: () => set({ seconds: Number(seconds.value) }),
    });
    replace(startupHost,
      h('summary', null, `Startup screen: ${on ? `${chosen.label.toLowerCase()}, ${cur.seconds} s` : 'off'}`),
      h('div', { class: 'stack' },
        wrapped(segmented([...choices, { value: 'off', label: 'Off' }], cur.animation, (animation) => set({ animation }))),
        cur.animation === 'custom' ? renderOwn()
          : on ? animationView(loadStartup(cur.animation), `The ${chosen.label.toLowerCase()} spinning`) : null,
        on ? field(`At most ${cur.seconds} ${cur.seconds === 1 ? 'second' : 'seconds'}`, seconds) : null,
        h('p', { class: 'small muted' }, on
          ? 'Plays when the dashboard is switched on, while it connects to the ECU. A click on the knob (or a button on the Live tab) skips it. After a crash or a voltage dip it is left out, so the values come back at once.'
          : 'The dashboard shows its first page as soon as it is switched on.')));
    startupHost.open = open;
  }

  // An animation from the dashboard, fetched once. Resolves to null when there is none
  // (no picture uploaded yet).
  function loadStartup(name) {
    if (!startupLoads.has(name)) {
      startupLoads.set(name, download(`/api/startup/${name}`).then(decodeAnimation, (e) => {
        if (e.status === 404 && name === 'custom') return null;
        startupLoads.delete(name);
        throw e;
      }));
    }
    return startupLoads.get(name);
  }

  // Your own: what is on the dashboard now, or the picture just chosen, converted.
  function renderOwn() {
    const screen = screenOf(st.device);
    const box = h('div', { class: 'stack' });
    const pickInput = h('input', {
      type: 'file', accept: 'image/*,.gif', hidden: true,
      onchange: () => { if (pickInput.files[0]) choosePicture(pickInput.files[0]); },
    });
    const pick = (label) => h('button', { type: 'button', onclick: () => pickInput.click() }, label);
    const u = ownUpload;
    if (u) {
      const fits = segmented(FITS, u.fit, (fit) => { if (!u.busy && fit !== u.fit) convertPicture({ ...u, fit }); });
      const info = u.error ? h('p', { class: 'small warn-text' }, u.error)
        : u.built ? h('p', { class: 'small muted' }, `${builtSummary(u.built, screen)} · ${kb(u.built.bytes.length)} of ${kb(MAX_UPLOAD_BYTES)}`)
          : h('p', { class: 'small muted' }, 'Converting…');
      const send = h('button', {
        type: 'button', class: 'primary', disabled: !u.built || u.busy, onclick: () => uploadPicture(),
      }, u.progress !== undefined ? `Uploading… ${Math.round(u.progress * 100)} %` : 'Upload to the dashboard');
      const cancel = h('button', { type: 'button', class: 'ghost', disabled: u.busy, onclick: () => { ownUpload = null; renderStartup(); } }, 'Cancel');
      replace(box,
        h('div', { class: 'small' }, `New: ${u.name}`),
        u.built ? animationView(decodeAnimation(u.built.bytes), `${u.name}, as the dashboard will show it`) : null,
        fits, info, h('div', { class: 'row' }, send, cancel));
      return box;
    }
    const note = h('p', { class: 'small muted' }, 'Looking on the dashboard…');
    const remove = h('button', { type: 'button', class: 'ghost', hidden: true, onclick: () => removePicture() }, 'Remove');
    const choose = pick('Choose a picture or GIF');
    replace(box, h('div', null), note, h('div', { class: 'row' }, choose, remove, pickInput));
    loadStartup('custom').then((anim) => {
      if (!anim) {
        note.textContent = 'No picture on the dashboard yet. Choose one from your phone: a photo, a logo or an animated GIF. It is made to fit here and then uploaded; the dashboard keeps it, also through updates.';
        return;
      }
      box.firstChild.replaceWith(animationView(anim, 'Your own picture'));
      note.textContent = `On the dashboard: ${builtSummary({ width: anim.width, height: anim.height, frameCount: anim.frameCount, frameMs: anim.frameMs }, screen)}`;
      choose.textContent = 'Choose another';
      remove.hidden = false;
    }, () => { note.textContent = 'The dashboard could not be reached.'; });
    return box;
  }

  function wrapped(el) {
    el.classList.add('wrap');
    return el;
  }

  function kb(bytes) {
    return `${Math.max(1, Math.round(bytes / 1024))} KB`;
  }

  function builtSummary(b, screen) {
    const scale = Math.min(Math.floor(screen.w / b.width), Math.floor(screen.h / b.height));
    const sharp = scale <= 1 ? 'full sharpness' : `${scale} × ${scale} screen pixels per pixel`;
    const motion = b.frameCount > 1 ? `${b.frameCount} frames, ${((b.frameCount * b.frameMs) / 1000).toFixed(1)} s, then again` : 'a still picture';
    return `${b.width} × ${b.height}, ${sharp}, ${motion}`;
  }

  // Reads the chosen file: a GIF by our own reader (all its frames), anything else by the
  // browser (one picture), at most twice the screen size.
  async function readPicture(file, gifMs = SECONDS_MAX * 1000) {
    const bytes = new Uint8Array(await file.arrayBuffer());
    if (bytes.length >= 6 && String.fromCharCode(...bytes.subarray(0, 3)) === 'GIF') {
      return decodeGif(bytes, { maxMs: gifMs || 1 });
    }
    let bitmap;
    try {
      bitmap = await createImageBitmap(file);
    } catch (e) {
      throw new Error('This file is not a picture the browser can read. Use a JPG, PNG, WebP or GIF.');
    }
    const screen = screenOf(st.device);
    const limit = 2 * Math.max(screen.w, screen.h);
    const s = Math.min(1, limit / Math.max(bitmap.width, bitmap.height));
    const w = Math.max(1, Math.round(bitmap.width * s));
    const hgt = Math.max(1, Math.round(bitmap.height * s));
    const canvas = document.createElement('canvas');
    canvas.width = w;
    canvas.height = hgt;
    const c2d = canvas.getContext('2d');
    c2d.imageSmoothingQuality = 'high';
    c2d.drawImage(bitmap, 0, 0, w, hgt);
    if (bitmap.close) bitmap.close();
    return { width: w, height: hgt, frames: [{ rgba: c2d.getImageData(0, 0, w, hgt).data, delayMs: 1000 }] };
  }

  async function choosePicture(file) {
    ownUpload = { name: file.name, fit: 'whole', busy: true };
    renderStartup();
    try {
      ownUpload.source = await readPicture(file);
    } catch (e) {
      ownUpload = { ...ownUpload, busy: false, error: e.message };
      renderStartup();
      return;
    }
    convertPicture(ownUpload);
  }

  // Makes the animation (may take a moment for a long GIF; the page shows "Converting…").
  function convertPicture(u) {
    ownUpload = { ...u, built: null, error: null, busy: true };
    renderStartup();
    setTimeout(() => {
      if (ownUpload.source !== u.source) return;  // another picture was chosen meanwhile
      try {
        const built = buildStartupAnimation(u.source, { fit: u.fit, screen: screenOf(st.device) });
        ownUpload = { ...ownUpload, built, busy: false };
      } catch (e) {
        ownUpload = { ...ownUpload, error: e.message, busy: false };
      }
      renderStartup();
    }, 30);
  }

  async function uploadPicture() {
    const u = ownUpload;
    ownUpload = { ...u, busy: true, progress: 0 };
    renderStartup();
    try {
      await upload('/api/startup/custom', new Blob([u.built.bytes]), (p) => {
        if (ownUpload && ownUpload.busy) {
          ownUpload.progress = p;
          renderStartup();
        }
      }, { method: 'PUT' });
    } catch (e) {
      ownUpload = { ...u, busy: false, error: e.message };
      renderStartup();
      return;
    }
    ownUpload = null;
    startupLoads.delete('custom');
    renderStartup();
    const saved = normalizeStartup(st.base && st.base.startup).animation === 'custom';
    toast(saved ? 'Uploaded. The dashboard shows it at the next start.' : 'Uploaded. Save to use it at the next start.', 'ok');
  }

  async function removePicture() {
    const saved = normalizeStartup(st.base && st.base.startup).animation === 'custom';
    const yes = await ask({
      title: 'Remove your picture?',
      body: saved ? 'It is the startup screen now: until you choose another, the dashboard starts without one.' : 'It is deleted from the dashboard.',
      ok: 'Remove', danger: true,
    });
    if (!yes) return;
    try {
      await api('DELETE', '/api/startup/custom');
    } catch (e) {
      toast(e.message, 'bad');
      return;
    }
    startupLoads.delete('custom');
    renderStartup();
  }

  // A round black screen with an animation, as large as it is on the dashboard (scaled down).
  // `anim` is a decoded animation or a promise of one.
  function animationView(anim, label) {
    const screen = screenOf(st.device);
    const canvas = h('canvas', { class: 'startup-preview', width: 1, height: 1, 'aria-label': label });
    const note = h('div', { class: 'small muted' });
    const box = h('div', { class: 'startup-box' }, h('div', { class: 'startup-screen' }, canvas), note);
    const show = (a) => {
      // The dashboard enlarges it by whole pixels; the preview circle is 200 px for the screen.
      const scale = Math.max(1, Math.min(Math.floor(screen.w / a.width), Math.floor(screen.h / a.height)));
      canvas.style.width = `${(a.width * scale * 200) / Math.max(screen.w, screen.h)}px`;
      canvas.style.height = `${(a.height * scale * 200) / Math.max(screen.w, screen.h)}px`;
      canvas.style.imageRendering = scale > 1 ? 'pixelated' : 'auto';
      canvas.width = a.width;
      canvas.height = a.height;
      const c2d = canvas.getContext('2d');
      const frames = Array.from({ length: a.frameCount }, (_, i) => {
        const img = c2d.createImageData(a.width, a.height);
        a.frame(i).forEach((c, k) => {
          const [r, g, b] = rgbFrom565(c);
          img.data[k * 4] = r;
          img.data[k * 4 + 1] = g;
          img.data[k * 4 + 2] = b;
          img.data[k * 4 + 3] = 255;
        });
        return img;
      });
      let i = 0;
      const tick = () => {
        if (!canvas.isConnected) return;  // the card was drawn again
        c2d.putImageData(frames[i], 0, 0);
        i = (i + 1) % frames.length;
        if (frames.length > 1) setTimeout(tick, a.frameMs);
      };
      setTimeout(tick, 0);  // once the canvas is on the page
    };
    if (anim && typeof anim.then === 'function') {
      note.textContent = 'Loading the animation…';
      anim.then((a) => {
        note.textContent = '';
        if (a) show(a);
      }, () => { note.textContent = 'The animation could not be loaded from the dashboard.'; });
    } else if (anim) {
      show(anim);
    }
    return box;
  }

  // The dots in a row with the RPM where each colour comes on.
  function shiftLegend(rpm) {
    const steps = stepSummary(rpm);
    const pic = svg('svg', { class: 'shift-legend', viewBox: '0 0 230 24', 'aria-hidden': 'true' },
      Array.from({ length: 11 }, (_, i) => svg('circle', { cx: 15 + i * 20, cy: 12, r: 8, fill: dotColor(i) })));
    const names = { green: 'Green', orange: 'Orange', red: 'Red', flash: 'All flash' };
    return h('div', { class: 'stack' }, pic,
      h('div', { class: 'small' }, steps.map((s, i) => h('span', { class: `shift-step ${s.color}` },
        `${names[s.color]} ${s.color === 'flash' ? 'at' : 'from'} ${s.from}${i < steps.length - 1 ? ' · ' : ' rpm'}`))));
  }

  // ---- gauges: the default look ----------------------------------------------------------

  // A value to show the look with: the first one with a gauge, else the RPM, else the first.
  // ---- page backgrounds ------------------------------------------------------------------

  function loadBgFiles(force = false) {
    if (!bgFiles || force) {
      bgFiles = api('GET', '/api/background').then((r) => {
        bgFiles = r;
        keepPlace(renderLook);
        return r;
      }, () => {
        bgFiles = { max: BACKGROUND_FILES.length, files: [], error: true };
        keepPlace(renderLook);
      });
    }
    return bgFiles;
  }

  // The file ids other pages use (in the draft and as saved), not counting page `index`.
  function filesInUse(index) {
    const used = new Set();
    for (const cfg of [st.draft, st.base]) {
      (cfg && cfg.pages || []).forEach((p, j) => {
        if (cfg === st.draft && j === index) return;
        const b = normalizeBackground(p.background);
        if (usesFile(b)) used.add(b.file);
      });
    }
    return used;
  }

  // Where an upload for page `index` goes: its own file when no other page uses it, else a free
  // place (an empty one first), else null.
  function uploadTarget(index) {
    const used = filesInUse(index);
    const mine = normalizeBackground(st.draft.pages[index].background).file;
    if (mine && !used.has(mine)) return mine;
    const there = new Set(((bgFiles && bgFiles.files) || []).map((f) => f.id));
    return BACKGROUND_FILES.find((id) => !used.has(id) && !there.has(id))
      || BACKGROUND_FILES.find((id) => !used.has(id)) || null;
  }

  // Changes the background of page `index`. `live`: while a slider moves (the previews follow,
  // the rest is redrawn when it lets go).
  function setBackground(index, next, live = false) {
    const page = st.draft.pages[index];
    if (!page) return;
    const stored = storedBackground({ ...normalizeBackground(page.background), ...next });
    if (stored) page.background = stored;
    else delete page.background;
    if (live) {
      showBackground(index);
      return;
    }
    changed({ pages: false, editor: false, look: true });
    showBackground(index);
  }

  // The previews of page `index` (the page editor's and the one in "Background and colours")
  // show its background as it is in the draft now.
  function showBackground(index) {
    if (backdrops.has(index)) backdrop(index);
    if (bgView && st.bgPage === index) setBgView();
  }

  function setBgView() {
    const index = st.bgPage;
    const page = st.draft.pages[index];
    const b = normalizeBackground(page && page.background);
    const other = backdrops.get(index);
    bgView.set({
      screen: screenInfo(), background: page && page.background, occupied: (other && other.occupied) || [],
      theme: { ...DEFAULT_THEME, ...(st.draft.theme || {}) }, version: bgVersions.get(b.file) || 0,
    });
  }

  // Everything about the background of one page: colour, picture or GIF, and the animal.
  function backgroundParts(index) {
    const d = st.draft;
    const page = d.pages[index];
    const b = normalizeBackground(page.background);
    if (!bgView) bgView = createBackgroundView();
    setBgView();
    const parts = [];
    if (d.pages.length > 1) {
      parts.push(h('div', { 'data-keep': 'bg-page' }, field('Page', wrapped(segmented(
        d.pages.map((_, j) => ({ value: j, label: `Page ${j + 1}` })), index,
        (j) => { st.bgPage = j; bgUpload = null; keepPlace(renderLook); })))));
    }
    parts.push(h('div', { class: 'bg-preview' },
      h('div', { class: 'page-preview screen-stack' }, bgView.el, screenOutline())));
    // Right under the preview, so what the animal does can be seen.
    if (b.animal) {
      parts.push(h('div', { class: 'row wrap-row bg-try', 'data-keep': 'bg-try' }, h('span', { class: 'small muted' }, 'Try it:'),
        TRIES[b.animal].map(([joke, label]) => h('button', { type: 'button', class: 'small', onclick: () => bgView.joke(joke) }, label)),
        h('button', { type: 'button', class: 'small', onclick: () => tryMood({ rpm: 800 }) }, 'Idling'),
        h('button', { type: 'button', class: 'small', onclick: () => tryMood({ rpm: 7000 }) }, 'High RPM'),
        h('button', { type: 'button', class: 'small', onclick: () => tryMood({ rpm: 7000, flash: true }) }, 'Shift lights')));
    }
    parts.push(h('div', { 'data-keep': 'bg-type' }, field('Background', wrapped(segmented(BACKGROUND_TYPES, b.type,
      (type) => { bgUpload = null; setBackground(index, { type }); })))));
    if (b.type === 'theme') {
      parts.push(h('p', { class: 'small muted' }, 'The page shows the background colour above.'));
    } else {
      parts.push(...fileParts(index, b));
    }
    const sizeLabel = h('span', null, `Size: ${ANIMAL_SIZES[b.animalSize - 1]}`);
    const size = h('input', {
      type: 'range', min: 1, max: ANIMAL_SIZES.length, step: 1, value: String(b.animalSize), 'aria-label': 'Animal size',
      oninput: () => {
        sizeLabel.textContent = `Size: ${ANIMAL_SIZES[Number(size.value) - 1]}`;
        setBackground(index, { animalSize: Number(size.value) }, true);
      },
      onchange: () => setBackground(index, { animalSize: Number(size.value) }),
    });
    parts.push(h('div', { 'data-keep': 'bg-animal' }, field('Animal', wrapped(segmented(CRITTER_ANIMALS, b.animal,
      (animal) => setBackground(index, { animal }))))));
    if (b.animal) {
      parts.push(h('label', { class: 'field', 'data-keep': 'bg-size' }, sizeLabel, size,
        h('div', { class: 'row between small muted' }, h('span', null, ANIMAL_SIZES[0]), h('span', null, ANIMAL_SIZES[ANIMAL_SIZES.length - 1]))));
    }
    parts.push(h('p', { class: 'small muted' }, b.animal
      ? 'It walks between your values and now and then does something funny; behind a value it goes under it. It dozes when the engine is off or idling, holds on at high RPM and is startled by the shift lights. The values come first: when the screen is busy the animal skips a step, the needle never does.'
      : 'A raccoon, cat or monkey from the startup screen can live on this page.'));
    const same = d.pages.every((p) => canonical(p.background || null) === canonical(page.background || null));
    if (d.pages.length > 1) {
      parts.push(h('div', { class: 'row' }, h('button', {
        type: 'button', class: 'small', disabled: same,
        onclick: () => {
          for (const p of d.pages) {
            if (page.background) p.background = clone(page.background);
            else delete p.background;
          }
          changed({ pages: false, editor: true, look: true });
          toast('Every page has this background now.', 'ok');
        },
      }, 'Use this background on every page')));
    }
    return parts;
  }

  // "Still while driving": for every page, shown when a page has something that moves.
  function stillParts() {
    const d = st.draft;
    const moves = d.pages.some((p) => {
      const b = normalizeBackground(p.background);
      return b.animal || (b.type === 'gif' && b.file);
    });
    if (!moves) return [];
    const still = { ...STILL, ...(d.stillWhileDriving || {}) };
    const setStill = (next) => {
      const v = { ...still, ...next };
      if (v.enabled === STILL.enabled && v.speed === STILL.speed && v.rpm === STILL.rpm) delete d.stillWhileDriving;
      else d.stillWhileDriving = v;
      changed({ pages: false, editor: false, look: true });
    };
    const parts = [h('h3', null, 'While driving'),
      h('div', { 'data-keep': 'bg-still' }, switchRow('Still while driving', still.enabled, (on) => setStill({ enabled: on }),
        'For every page: above this speed the background stops moving (above this RPM when there is no speed).'))];
    if (still.enabled) {
      const num = (label, value, max, k) => {
        const input = h('input', {
          type: 'number', inputMode: 'numeric', min: 0, max, step: 1, value: String(value),
          onchange: () => {
            const v = Math.round(Number(input.value));
            if (Number.isFinite(v)) setStill({ [k]: Math.max(0, Math.min(max, v)) });
            else input.value = String(value);
          },
        });
        return field(label, input);
      };
      parts.push(h('div', { class: 'grid2' }, num('Speed (km/h)', still.speed, 300, 'speed'), num('RPM', still.rpm, 20000, 'rpm')));
    }
    return parts;
  }

  // The outline of the screen over a background preview.
  function screenOutline() {
    const sc = screenInfo();
    return svg('svg', { class: 'preview', viewBox: `0 0 ${sc.w} ${sc.h}`, 'aria-hidden': 'true' },
      screenShape(sc.w, sc.h, sc.round));
  }

  let moodTimer = 0;
  function tryMood(input) {
    const mood = { rpm: input.rpm, speed: null, flash: !!input.flash };
    previewCar(carMood(mood));
    clearTimeout(moodTimer);
    moodTimer = setTimeout(() => previewCar(null), 6000);
  }

  // The picture or GIF of page `i`: what is on the dashboard, upload a new one, darken.
  function fileParts(i, b) {
    const gif = b.type === 'gif';
    const parts = [];
    const files = bgFiles && !bgFiles.then ? bgFiles : null;
    if (!files) loadBgFiles();
    const u = bgUpload && bgUpload.page === i && bgUpload.gif === gif ? bgUpload : null;
    const pickInput = h('input', {
      type: 'file', accept: gif ? '.gif,image/gif' : 'image/*', hidden: true,
      onchange: () => { if (pickInput.files[0]) chooseBackground(i, gif, pickInput.files[0]); },
    });
    if (u) {
      const screen = screenOf(st.device);
      const info = u.error ? h('p', { class: 'small warn-text' }, u.error)
        : u.built ? h('p', { class: 'small muted' }, `${builtSummary(u.built, screen)} · ${kb(u.built.bytes.length)} of ${kb(MAX_UPLOAD_BYTES)}`)
          : h('p', { class: 'small muted' }, 'Converting…');
      parts.push(h('div', { class: 'small' }, `New: ${u.name}`),
        u.built ? animationView(decodeAnimation(u.built.bytes), `${u.name}, as the dashboard will show it`) : null,
        wrapped(segmented(FITS, u.fit, (fit) => { if (!u.busy && fit !== u.fit) convertBackground({ ...u, fit }); })),
        info,
        h('div', { class: 'row' },
          h('button', { type: 'button', class: 'primary', disabled: !u.built || u.busy, onclick: () => uploadBackground(i) },
            u.progress !== undefined ? `Uploading… ${Math.round(u.progress * 100)} %` : 'Upload to the dashboard'),
          h('button', { type: 'button', class: 'ghost', disabled: u.busy, onclick: () => { bgUpload = null; keepPlace(renderLook); } }, 'Cancel')));
    } else {
      const list = files ? files.files.filter((f) => (gif ? f.frames > 1 : f.frames === 1) || f.id === b.file) : [];
      const used = filesInUse(-1);
      if (files && files.error) parts.push(h('p', { class: 'small warn-text' }, 'The pictures on the dashboard could not be listed.'));
      if (list.length) {
        parts.push(h('div', { class: 'bg-files', 'data-keep': 'bg-files' }, list.map((f) => bgFileTile(i, f, f.id === b.file, used.has(f.id)))));
      }
      parts.push(h('div', { class: 'row', 'data-keep': 'bg-choose' },
        h('button', { type: 'button', onclick: () => pickInput.click() }, gif ? 'Choose a GIF' : 'Choose a picture'), pickInput),
      h('p', { class: 'small muted' }, files
        ? `${gif ? 'An animated GIF from your phone loops on the screen, as fast as the dashboard can: behind gauges a GIF that changes all over plays slowly, less than a frame a second (one where a small part moves, or a picture with an animal, runs more smoothly).' : 'A photo or logo from your phone.'} It is made to fit here, then uploaded; ${files.files.length} of ${files.max} places on the dashboard are used${files.free !== undefined ? `, ${kb(files.free)} free` : ''}. Pages can share one.`
        : 'Looking on the dashboard…'));
    }
    if (usesFile(b) || u) {
      const label = h('span', null, `Darken: ${b.darken} %`);
      const darken = h('input', {
        type: 'range', min: 0, max: MAX_DARKEN, step: 5, value: String(b.darken), 'aria-label': 'Darken',
        oninput: () => {
          label.textContent = `Darken: ${darken.value} %`;
          setBackground(i, { darken: Number(darken.value) }, true);  // the previews follow at once
        },
        onchange: () => setBackground(i, { darken: Number(darken.value) }),
      });
      parts.push(h('label', { class: 'field', 'data-keep': 'bg-darken' }, label, darken));
    }
    parts.push(h('div', { class: 'banner banner-warn small' },
      'An AMOLED screen can burn in: a still, bright picture leaves a shadow after many hours. Darken it, keep Pixel shift on (under Screen), or choose a dark picture.'));
    return parts;
  }

  function bgFileTile(i, f, on, inUse) {
    const pic = h('canvas', { class: 'bg-thumb', width: 64, height: 64, 'aria-hidden': 'true' });
    loadBackgroundFile(f.id, bgVersions.get(f.id) || 0).then((p) => {
      const c = pic.getContext('2d');
      c.imageSmoothingEnabled = false;
      const k = Math.min(64 / p.width, 64 / p.height);
      c.drawImage(p.frames[0], (64 - p.width * k) / 2, (64 - p.height * k) / 2, p.width * k, p.height * k);
    }).catch(() => {});
    return h('div', { class: `bg-file${on ? ' on' : ''}` },
      h('button', { type: 'button', class: 'bg-pick', 'aria-pressed': String(on), onclick: () => setBackground(i, { file: f.id }) },
        pic, h('span', { class: 'small' }, f.frames > 1 ? `GIF ${f.id}` : `Picture ${f.id}`)),
      !on && !inUse ? h('button', { type: 'button', class: 'ghost small', onclick: () => removeBackground(f.id) }, 'Remove') : null);
  }

  async function removeBackground(id) {
    const yes = await ask({ title: 'Remove this picture?', body: 'No page uses it. It is deleted from the dashboard.', ok: 'Remove', danger: true });
    if (!yes) return;
    try {
      await api('DELETE', `/api/background/${id}`);
    } catch (e) {
      toast(e.message, 'bad');
      return;
    }
    forgetBackgroundFile(id);
    bgVersions.set(id, (bgVersions.get(id) || 0) + 1);
    await loadBgFiles(true);
    showBackground(st.bgPage);
  }

  async function chooseBackground(page, gif, file) {
    bgUpload = { page, gif, name: file.name, fit: 'fill', busy: true };
    keepPlace(renderLook);
    try {
      const src = await readPicture(file, gif ? BG_GIF_MS : 0);
      bgUpload.source = gif ? src : { ...src, frames: [src.frames[0]] };
    } catch (e) {
      bgUpload = { ...bgUpload, busy: false, error: e.message };
      keepPlace(renderLook);
      return;
    }
    convertBackground(bgUpload);
  }

  function convertBackground(u) {
    bgUpload = { ...u, built: null, error: null, busy: true };
    keepPlace(renderLook);
    setTimeout(() => {
      if (!bgUpload || bgUpload.source !== u.source) return;
      try {
        const built = buildStartupAnimation(u.source, { fit: u.fit, screen: screenOf(st.device), maxMs: BG_GIF_MS });
        bgUpload = { ...bgUpload, built, busy: false };
      } catch (e) {
        bgUpload = { ...bgUpload, error: e.message, busy: false };
      }
      keepPlace(renderLook);
    }, 30);
  }

  async function uploadBackground(index) {
    const u = bgUpload;
    await loadBgFiles();
    const id = uploadTarget(u.page);
    if (!id) {
      bgUpload = { ...u, error: `All ${BACKGROUND_FILES.length} places for pictures are used by other pages. Give a page another background first, or let pages share a picture.` };
      keepPlace(renderLook);
      return;
    }
    bgUpload = { ...u, busy: true, progress: 0 };
    keepPlace(renderLook);
    try {
      await upload(`/api/background/${id}`, new Blob([u.built.bytes]), (p) => {
        if (bgUpload && bgUpload.busy) {
          bgUpload.progress = p;
          keepPlace(renderLook);
        }
      }, { method: 'PUT' });
    } catch (e) {
      bgUpload = { ...u, busy: false, error: e.message };
      keepPlace(renderLook);
      return;
    }
    bgUpload = null;
    forgetBackgroundFile(id);
    bgVersions.set(id, (bgVersions.get(id) || 0) + 1);
    await loadBgFiles(true);
    setBackground(index, { file: id });
    toast('Uploaded. Save to show it on the screen.', 'ok');
  }

  // "Background and colours": the colours of every page, and each page's background.
  let lookFor = '';  // backgroundsKey() when "Background and colours" was drawn
  function backgroundsKey() {
    return st.draft.pages.map((p) => canonical(p.background || null)).join('|');
  }

  function renderLook() {
    const d = st.draft;
    const open = lookHost.open;
    lookFor = backgroundsKey();
    const theme = { ...DEFAULT_THEME, ...(d.theme || {}) };
    st.bgPage = Math.max(0, Math.min(st.bgPage, d.pages.length - 1));
    const colorInputs = THEME_FIELDS.map(([key, label]) => {
      const input = h('input', {
        type: 'color', value: theme[key].toLowerCase(), 'aria-label': label,
        oninput: () => {
          d.theme = { ...theme, ...(d.theme || {}), [key]: input.value.toUpperCase() };
          changed({ pages: false, editor: false });
          if (key === 'background') showBackground(st.bgPage);
        },
      });
      return h('label', { class: 'row', style: { gap: '8px' } }, input, h('span', null, label));
    });
    replace(lookHost,
      h('summary', null, 'Background and colours'),
      h('div', { class: 'stack' },
        h('h3', null, 'Colours'),
        h('p', { class: 'small muted' }, 'For every page: the background and the numbers, labels, units and bars of the values. Gauges have their colours in their look: tap a gauge on a "Your own" page.'),
        h('div', { class: 'row', style: { gap: '14px' } }, colorInputs),
        h('div', { class: 'row', 'data-keep': 'theme-reset' }, h('button', { class: 'small', onclick: () => { d.theme = { ...DEFAULT_THEME, needle: theme.needle }; changed({ pages: false, editor: true, look: true }); } }, 'Default colours')),
        h('h3', null, 'Page background'),
        ...backgroundParts(st.bgPage),
        ...stillParts()));
    lookHost.open = open;
  }

  const sendBrightness = debounce(async (v) => {
    try {
      await api('PUT', '/api/device', { brightness: v });
    } catch (e) {
      toast(e.message, 'bad');
    }
  }, 120);

  function renderScreen() {
    const d = st.draft;
    const open = screenHost.open;
    const dev = st.device || { brightness: 200, rotation: 0 };
    const pct = (v) => `${Math.round((v / 255) * 100)}%`;
    const label = h('span', null, `Brightness: ${pct(dev.brightness)}`);
    const bright = h('input', {
      type: 'range', min: 8, max: 255, step: 1, value: String(dev.brightness), 'aria-label': 'Brightness',
      oninput: () => {
        dev.brightness = Number(bright.value);
        label.textContent = `Brightness: ${pct(dev.brightness)}`;
        sendBrightness(dev.brightness);
      },
    });
    const rotation = segmented([0, 1, 2, 3].map((q) => ({ value: q, label: `${q * 90}°` })), dev.rotation, async (q) => {
      try {
        const res = await api('PUT', '/api/device', { rotation: q });
        st.device = res;
        st.layouts = await api('GET', '/api/layouts');
        renderAll();
        schedulePreview();
      } catch (e) {
        toast(e.message, 'bad');
      }
    });
    const refresh = clampRefresh(d.refresh ?? 5);
    const refreshNote = h('div', { class: 'small muted' }, refreshText(refresh));
    const refreshLabel = h('span', null, `Refresh speed: ${refresh}`);
    const refreshInput = h('input', {
      type: 'range', min: 0, max: REFRESH_MAX, step: 1, value: String(refresh), 'aria-label': 'Refresh speed',
      oninput: () => {
        d.refresh = clampRefresh(refreshInput.value);
        refreshLabel.textContent = `Refresh speed: ${d.refresh}`;
        refreshNote.textContent = refreshText(d.refresh);
        changed({ pages: false, editor: false });
      },
    });
    replace(screenHost,
      h('summary', null, 'Screen'),
      h('div', { class: 'stack' },
        h('label', { class: 'field' }, label, bright),
        field('Rotation', rotation, 'Turns the picture in quarter turns, for how the screen is mounted.'),
        h('p', { class: 'small muted' }, 'Brightness and rotation change at once and are saved by themselves.'),
        h('label', { class: 'field' }, refreshLabel, refreshInput, refreshNote,
          h('div', { class: 'small muted' }, '0 is calm (one new number every 2 seconds), 10 shows every change. Averaging keeps values like AFR readable. The big value always runs at full speed.')),
        h('div', { 'data-keep': 'pixel-shift' }, switchRow('Pixel shift', d.pixelShift !== false, (on) => { d.pixelShift = on; changed({ pages: false, editor: false }); },
          'Moves the picture a few pixels now and then, so the AMOLED screen does not burn in.'))));
    screenHost.open = open;
  }

  function renderSaveBar() {
    const show = dirty();
    saveBar.hidden = !show;
    document.body.classList.toggle('has-savebar', show);
    if (!show) return;
    replace(saveBar,
      h('div', { class: 'grow' }, 'Unsaved changes'),
      h('button', { disabled: st.saving, onclick: discard }, 'Discard'),
      h('button', { class: 'primary', disabled: st.saving, onclick: () => save() }, st.saving ? 'Saving…' : 'Save'));
  }

  // ---- start -------------------------------------------------------------------------

  replace(pagesHost, h('p', { class: 'muted' }, 'Loading the screen settings…'));
  await loadAll();
  renderAll();
  schedulePreview();

  // Someone else changed the screen (knob, another phone, console): follow it.
  const off = live.on((msg) => {
    if (msg.t === 'live' && msg.gen !== st.gen) followServer(msg.pg);
  });
  const onVisible = () => { if (document.visibilityState === 'visible') followServer(); };
  document.addEventListener('visibilitychange', onVisible);

  return () => {
    off();
    document.removeEventListener('visibilitychange', onVisible);
    saveBar.remove();
    document.body.classList.remove('has-savebar');
    schedulePreview.flush = () => {};
    dirtyNow = () => false;
  };
}
