// Display: pages and their layouts, which value goes where, with a preview of the selected page.
// The other parts of the screen settings each have a card of their own: the value list
// (display_values.js), the pages that switch by themselves (display_rules.js), the units (display_units.js), the shift lights (display_shift.js), the
// startup screen (display_startup.js), the colours and page backgrounds (display_look.js), the
// screen (display_screen.js) and the motion sensor (display_motion.js). Edits stay in a draft until Save; the brightness and rotation apply at
// once. A page with the layout "Your own" is edited by dragging (pages/layout_editor.js), its
// gauges' designs too.

import { api } from '../api.js';
import { DISPLAY_DRAFT, clearDraft, loadDraft, saveDraft } from '../store.js';
import { CUSTOM_ID, emptyCustom, fromPreview, fullScreenGauge, itemSummary } from '../model/custom_layout.js';
import { createLayoutEditor } from './layout_editor.js';
import { gaugeSvg } from './gauge_svg.js';
import { pickFromGallery } from './gauge_gallery.js';
import { lampsSvg, numberSvg, screenPreview } from './screen_svg.js';
import { DESIGNS, storedLook } from '../model/gauge_design.js';
import { STYLES, designOf, designValues, gaugeFraction, gaugeMiddle, gaugeScale, gaugeZones, hasDial } from '../model/gauge.js';
import { filledParts, keysOf, sampleParts } from '../model/gauge_values.js';
import { gradientTints } from '../model/gradient.js';
import { coldSample, normalizeColdEngine } from '../model/cold_engine.js';
import { LABEL_ALIGNS } from '../model/label_align.js';
import { MAX_MAPS } from '../model/correction_map.js';
import { differentMaps, firstMap, mapNotes, restartedMaps, shareRules, tooManyMaps } from '../model/map_items.js';
import { motionOf, motionState } from '../model/motion.js';
import { catalogEntry, differenceChoices } from '../model/own_values.js';
import { normalizeShiftLight, shiftLamps } from '../model/shift_light.js';
import { shownUnit } from '../model/shown_unit.js';
import { pageRulesOf, rulesOfPage } from '../model/page_rules.js';
import { ownNumber, shownNumber } from '../profile/units.js';
import { ask, createPressWatch, createSaveBar, debounce, field, firstWrong, h, opensKeyboard, replace, segmented, showField, svg, switchRow } from '../ui.js';
import {
  MAX_PAGES, addPage, canonical, clone, commonAlign, commonStyle, movePage, removePage, sameConfig, setAllAligns, setAllStyles,
  setAuto, setSlot, setSlotAlign, setSlotStyle, slotAlign, slotLabel, slotStyle, switchLayout, lookOf, themeOf, unofferedLabel, valueDisplay,
} from '../model/screen.js';
import { createLookCard } from './display_look.js';
import { createMotionCard } from './display_motion.js';
import { createRulesCard } from './display_rules.js';
import { openPageFile, removePictures, savePage } from './display_share.js';
import { createScreenCard } from './display_screen.js';
import { createShiftCard } from './display_shift.js';
import { createStartupCard } from './display_startup.js';
import { createUnitsCard } from './display_units.js';
import { createValuesCard } from './display_values.js';

// The page-wide choice above the slots: one style for all of them.
const PAGE_STYLES = [
  { value: 'number', label: 'Numbers' }, { value: 'gauge', label: 'Gauges' }, { value: 'both', label: 'Both' },
];

let dirtyNow = () => false;
let kept = true;  // the draft, for when this tab opens again

export function isDirty() {
  return dirtyNow();
}

export async function canLeave() {
  if (kept || !isDirty()) return true;
  return ask({ title: 'Leave without saving?', body: 'This browser does not let the page keep your changes, so they are gone when you leave this tab.', ok: 'Leave', cancel: 'Stay', danger: true });
}

export async function mount(view, ctx) {
  const { live, catalog, toast, navigate } = ctx;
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
    uploadPage: null, // the page of the draft that gets the picture that is on its way
    openValue: null,  // key of the value whose editor is open
    bgPage: 0,        // the page whose background "Background and colours" shows
    opened: [],       // pictures on the dashboard that came with a page opened in this draft
    saving: false,
  };

  const dirty = () => st.draft && st.base && !sameConfig(st.draft, st.base);
  dirtyNow = dirty;

  // The editor of a custom page; kept while it is shown, so selection and undo survive.
  let editor = null;
  let editorFor = null;  // the "custom" object it edits
  let ruleNow = null;    // the rule that has its page on the screen, from the live messages
  const showHost = h('span');

  // Page structure: the pages and the editor of the selected one, then a card for each of the
  // rest. The cards draw from `st` and report edits with changed().
  const conflictHost = h('div');
  const pagesHost = h('section', { class: 'card' });
  const editorHost = h('section', { class: 'card' });
  const shared = { st, toast, changed, keepPlace, renderAll, screenInfo, saveBase, latest, hold, schedulePreview: () => schedulePreview() };
  const valuesCard = createValuesCard(shared);
  const rulesCard = createRulesCard(shared);
  const unitsCard = createUnitsCard(shared);
  const shiftCard = createShiftCard(shared);
  const startupCard = createStartupCard(shared);
  const lookCard = createLookCard(shared);
  const screenCard = createScreenCard(shared);
  const motionCard = createMotionCard(shared);
  replace(view, conflictHost, pagesHost, editorHost,
    rulesCard.el, valuesCard.el, unitsCard.el, shiftCard.el, startupCard.el, lookCard.el, screenCard.el, motionCard.el);
  const saveBar = createSaveBar();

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
    let stored = first ? loadDraft(DISPLAY_DRAFT) : null;
    if (stored?.draft && sameConfig(stored.draft, screen.config)) {  // saved, although the answer did not come any more
      clearDraft(DISPLAY_DRAFT);
      stored = null;
    }
    const prevBase = st.base;
    st.gen = screen.gen;
    st.base = screen.config;
    if (stored && stored.draft && !sameConfig(stored.draft, stored.base)) {
      st.draft = stored.draft;
      st.selected = stored.selected || 0;
      st.opened = stored.opened || [];
      if (stored.conflict || !sameIgnoringPage(stored.base, screen.config)) st.conflict = 'changed';
      else if (stored.draft.activePage === stored.base.activePage) st.draft.activePage = screen.config.activePage;
    } else if (!st.draft || !dirtyAgainst(prevBase)) {
      newDraft(screen.config);
    } else if (sameConfig(st.draft, screen.config)) {  // a save of which the answer did not come
      st.conflict = null;
      clearDraft(DISPLAY_DRAFT);
      toast('Your last changes were saved after all.', 'ok', 5000);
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

  // The draft starts again as `config`. The page that a picture is on its way to is another object then.
  function newDraft(config) {
    const at = st.draft ? st.draft.pages.indexOf(st.uploadPage) : -1;
    st.draft = clone(config);
    st.uploadPage = st.draft.pages[at] ?? null;
  }

  const keepDraft = () => {
    kept = saveDraft(DISPLAY_DRAFT, { base: st.base, draft: st.draft, selected: st.selected, opened: st.opened, conflict: st.conflict });
  };

  function dirtyAgainst(base) {
    return base && st.draft && !sameConfig(st.draft, base);
  }

  function sameIgnoringPage(a, b) {
    if (!a || !b) return false;
    return canonical({ ...a, activePage: 0 }) === canonical({ ...b, activePage: 0 });
  }

  // ---- edits -------------------------------------------------------------------------

  // After every edit: keep the draft, update the save bar and redraw what changed, with the
  // control that was used where it was on the screen.
  const press = createPressWatch();
  let gone = false;  // another tab is open: what still comes of an upload may not touch the draft that is there by then
  function changed({
    pages = true, editor = true, values = false, units = false, look = false, shift = false, startup = false, rules = false,
  } = {}) {
    if (gone) return;
    keepDraft();
    const draw = () => {
      if (pages) renderPages();
      if (editor) renderEditor();
      if (rules || pages || values || units) rulesCard.render();  // they name pages, values and units
      if (values) valuesCard.render();
      if (units) unitsCard.render();
      if (shift || values || units) shiftCard.render();  // it names a value and its unit
      if (startup) startupCard.render();
      // Pages added, moved or removed: the page backgrounds follow.
      if (look || lookCard.stale()) lookCard.render();
    };
    press.after(() => { if (!gone) keepPlace(draw); });
    renderSaveBar();
    schedulePreview();
  }

  // `view` stays when the tab goes.
  const listening = [];
  function onView(type, fn, capture = false) {
    view.addEventListener(type, fn, capture);
    listening.push(() => view.removeEventListener(type, fn, capture));
  }
  let touched = null;
  onView('pointerdown', (e) => { touched = e.target; }, true);
  onView('keydown', (e) => { touched = e.target; }, true);
  // Redraws with `fn` and scrolls back so the control just used (or its part of the page,
  // marked with data-keep, or its card) stays where it was: nothing jumps away under the finger.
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

  // Asks the dashboard how a fixed layout looks now. Not for a page of "Your own": its editor draws
  // that itself, and drawing it again would take a slider or colour picker from under the finger.
  const schedulePreview = debounce(async () => {
    const index = st.selected;
    if (st.draft.pages[index]?.layout === CUSTOM_ID) return;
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
    if (tooManyMaps(st.draft)) {
      toast(`Not saved: the pages have ${differentMaps(st.draft).length} different correction maps, and the dashboard keeps at most ${MAX_MAPS}. Two that measure the same are one map.`, 'bad', 8000);
      return;
    }
    const wrong = firstWrong(view);
    if (wrong) {
      toast(`Not saved: "${wrong.getAttribute('aria-label')}" has something in it that cannot be used.`, 'bad', 8000);
      showField(wrong);
      return;
    }
    lock(true);
    renderSaveBar();
    try {
      if (await conflicts()) return;
      const other = restartedMaps(st.base, st.draft);
      const restarted = other.length ? await askRestart(other) : [];
      if (!restarted) return;
      const body = clone(st.draft);
      if (activePage !== undefined) body.activePage = activePage;
      // An upload that is ready while this goes on changes the draft: that is not saved, so it stays.
      const allSaved = () => {
        st.draft.activePage = body.activePage;
        return canonical(st.draft) === canonical(body);
      };
      const res = await api('PUT', '/api/screen', JSON.stringify(body));
      try {
        // A page that is asked for wins from the rules; one that is only saved does not.
        if (activePage !== undefined) await api('POST', '/api/page', { index: activePage });
        await takeSaved(allSaved);
      } catch (e) {
        // It is saved. How the dashboard wrote it comes with the next look (followServer).
        st.base = body;
        st.conflict = null;
        if (allSaved()) dropDraft(body);
        else keepDraft();
      }
      st.opened = [];
      // What does not fit any more. When it stays, it only takes some room (Logs tab).
      for (const id of restarted) await api('DELETE', `/api/maps/${id}`).catch(() => {});
      const notes = (res.warnings || []).filter(Boolean);
      if (dirty()) notes.push('What was uploaded meanwhile is not on the screen yet: save once more.');
      toast(notes.length ? `Saved. Note: ${notes.join(' ')}` : 'Saved. The screen shows it now.', 'ok', notes.length ? 7000 : 3000);
    } catch (e) {
      toast(`Not saved: ${e.message}`, 'bad', 6000);
    } finally {
      lock(false);
      renderAll();
      schedulePreview();
    }
  }

  // What somebody else saved meanwhile. Live messages say so as well, but not to a phone that was out of reach until now.
  // Throws when the dashboard does not answer: what is not known may not be saved over.
  async function latest() {
    await checking;
    await readServer();
  }

  // Whether a save would undo that.
  async function conflicts() {
    await latest();
    if (!st.conflict) return false;
    window.scrollTo(0, 0);  // where the question is
    toast('Not saved yet: choose at the top of this page whose changes to keep.', 'bad', 6000);
    return true;
  }

  // The maps `keys` measure something else now, so they start again and what they collected goes: asks first when
  // there is something. Resolves to the ids of those maps, or null to not save.
  async function askRestart(keys) {
    const maps = await api('GET', '/api/maps').then((r) => r.maps).catch(() => null);
    const gone = (maps || []).filter((m) => keys.includes(m.key) && m.cells.length);
    if (maps && !gone.length) return [];
    const readings = gone.flatMap((m) => m.cells).reduce((n, [, count]) => n + count, 0);
    const ok = await ask({
      title: 'Start the map again?',
      body: `A correction map measures something else now: other points or other values. What it collected${maps ? ` (${readings} readings)` : ''} does not fit that and is cleared. You can copy the numbers first, on the Logs tab.`,
      ok: 'Save and start again', danger: true,
    });
    return ok ? gone.map((m) => m.id) : null;
  }

  // No edits while saving: the page takes over what was saved, and they would be gone.
  let locks = 0;
  function lock(on) {
    locks += on ? 1 : -1;
    st.saving = locks > 0;
    if (!gone) view.inert = st.saving;
  }

  // The same around something else that no save may come in between of.
  async function hold(fn) {
    lock(true);
    renderSaveBar();
    try {
      return await fn();
    } finally {
      lock(false);
      if (!gone) renderSaveBar();
    }
  }

  // Takes the saved display.json as the dashboard has it now. `asDraft()`: whether the draft becomes it
  // too (after a save, or "Use theirs"); otherwise the draft stays and overwrites it at the next
  // save ("Keep mine").
  async function takeSaved(asDraft) {
    const screen = await api('GET', '/api/screen');
    st.base = screen.config;
    st.gen = screen.gen;
    st.conflict = null;
    if (asDraft()) {
      dropDraft(st.draft);
      newDraft(screen.config);
    } else if (!gone) {
      keepDraft();
    }
  }

  // `saved` needs no draft any more. This tab can have been left meanwhile, and opened again with more changes.
  function dropDraft(saved) {
    const stored = gone ? loadDraft(DISPLAY_DRAFT) : null;
    if (!stored?.draft || sameConfig(stored.draft, saved)) clearDraft(DISPLAY_DRAFT);
  }

  // Saves `config`, the saved settings with one change, without the draft's own changes, and
  // takes it as what is saved; the draft stays. For what cannot wait for Save: the pages of a
  // picture that was removed from the dashboard. Throws when it is not saved.
  async function saveBase(config) {
    const { conflict } = st;
    lock(true);
    try {
      await api('PUT', '/api/screen', JSON.stringify(config));
      try {
        await takeSaved(() => false);
        st.conflict = conflict;  // that question is still open
        if (!gone) keepDraft();
      } catch (e) {
        st.base = config;  // how the dashboard wrote it comes with the next look (followServer)
      }
    } finally {
      lock(false);
    }
  }

  async function discard() {
    const ok = await ask({ title: 'Discard your changes?', body: 'The screen keeps the settings it has now.', ok: 'Discard', danger: true });
    if (!ok) return;
    newDraft(st.base);
    st.conflict = null;
    clearDraft(DISPLAY_DRAFT);
    st.selected = Math.min(st.selected, st.draft.pages.length - 1);
    renderAll();
    schedulePreview();
    await dropOpened();
  }

  // The pictures that came with an opened page go again when it is not kept, unless a page that is saved
  // shows one of them by now.
  async function dropOpened() {
    const kept = lookCard.pictures.taken();
    const gone = st.opened.filter((id) => !kept.has(id));
    st.opened = [];
    if (!gone.length) return;
    await removePictures(gone);
    for (const id of gone) await lookCard.pictures.uploaded(id);
  }

  // Adds a page from a file to the draft (display_share.js).
  async function openFile() {
    const opened = await openPageFile({ st, toast, screenInfo, taken: lookCard.pictures.taken });
    if (!opened) return;
    st.selected = opened.index;
    st.bgPage = opened.index;
    st.preview = null;
    st.opened = [...st.opened, ...opened.files];
    changed({ values: true, look: true });  // first: so it is kept when another tab opens now
    for (const id of opened.files) await lookCard.pictures.uploaded(id);
    if (gone) return;
    if (opened.files.length) changed({ look: true });
    toast(`Page ${opened.index + 1} is the page from the file. Save to keep it.`, 'ok', 5000);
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
  // Not while somebody types: the field would be made again, with half of a number in it. Nor while a window is open: it writes
  // to the part of the draft that it was opened for.
  let checking = null;  // a promise, while it asks
  let waiting = false;  // it did not follow, as somebody was busy
  const typing = () => opensKeyboard(document.activeElement) && view.contains(document.activeElement);
  const busy = () => typing() || !!editor?.dragging() || !!document.querySelector('.overlay');
  function followServer(pg) {
    if (st.gen === null || st.saving || (waiting && busy())) return checking;
    waiting = false;
    checking ??= readServer(pg, true).catch(() => {}).finally(() => { checking = null; });  // again next time
    return checking;
  }
  onView('focusout', () => {
    setTimeout(() => {  // the next field may have the cursor by then
      if (waiting) followServer();
    });
  });

  async function readServer(pg, canWait = false) {
    if (st.cat && pg !== undefined && pg !== st.cat.pg) {
      st.cat = await catalog.get(true);
      st.signals = null;  // those of the other profile
    }
    const screen = await api('GET', '/api/screen');
    if (screen.gen === st.gen) return;
    if (canWait && busy()) {
      waiting = true;
      return;
    }
    const before = canonical(st.draft);
    adoptServer(screen, false);
    renderAll();
    if (canonical(st.draft) !== before) schedulePreview();
  }

  // ---- rendering ---------------------------------------------------------------------

  // The page that is edited: it can have colours and a default look of its own.
  const pageNow = () => st.draft.pages[st.selected];

  // What a value's dial looks like: its scale, the zones of its alerts and the needle colour.
  // `own`: an item's own look; otherwise the default look of the Display tab. `item`: where it puts
  // the zones and the middle of its design.
  function gaugeLook(key, own, item) {
    const scale = gaugeScale(key, st.draft, st.cat);
    const v = st.draft.values.find((x) => x.key === key);
    const unit = shownUnit(key, st.draft);
    const place = (n) => (Number.isFinite(n) ? gaugeFraction(shownNumber(unit, n), scale) : undefined);
    const autoMiddle = place(gaugeMiddle(key));
    const ifCold = key === 'rpm' ? coldNow() : undefined;
    return {
      cold: normalizeColdEngine(st.draft.coldEngine).enabled ? ifCold : undefined, coldSample: ifCold,
      tints: tintsOf(key),
      scale, zones: gaugeZones(v && v.alerts, scale, unit), theme: themeOf(st.draft, pageNow()),
      look: own || lookOf(st.draft, pageNow()),
      values: item && designValues(designOf(item.look)) > 1 ? gaugeValues(item) : undefined,
      low: place(item?.zoneLow), high: place(item?.zoneHigh), middle: place(item?.middle) ?? autoMiddle, autoMiddle,
    };
  }

  // What the design Limit shows while the engine is cold.
  function coldNow() {
    const key = normalizeColdEngine(st.draft.coldEngine).key || 'oil_temp';
    const unit = shownUnit(key, st.draft);
    const { label, unit: text } = valueDisplay(key, st.draft, st.cat);
    return coldSample(st.draft, { label, unit: text, shown: (n) => shownNumber(unit, n) });
  }

  // What to say with a gauge in the design Limit of value `key` when it has no limit to mark.
  function limitNote(key) {
    if (key !== 'rpm') return 'This design marks the lower RPM of a cold engine, so it only does something for the RPM.';
    return normalizeColdEngine(st.draft.coldEngine).enabled ? ''
      : 'The mark and the lines under the number only show while the engine is cold. That is off now: turn on "Lower RPM while the engine is cold" under Shift lights.';
  }

  // The colours that the gradient of a value gives it at a number as it is shown.
  function tintsOf(key) {
    const g = st.draft.values.find((x) => x.key === key)?.gradient;
    const unit = shownUnit(key, st.draft);
    return g ? (shown) => gradientTints(g, ownNumber(unit, shown)) : undefined;
  }

  // The values of a gauge with more than one, for gaugeSvg(). One that is off or that the profile does not have is not used,
  // but in a `sample`, a picture of a design to choose from: that shows all of it, as those of the designs with one value do.
  function gaugeValues(item, { sample = false } = {}) {
    return (sample ? sampleParts(item) : filledParts(item)).map((part) => {
      const d = part.key ? valueDisplay(part.key, st.draft, st.cat) : null;
      if (!d || (!sample && (d.off || !d.available))) return { used: false };
      const scale = gaugeScale(part.key, st.draft, st.cat, part);
      const alerts = st.draft.values.find((x) => x.key === part.key)?.alerts;
      return { ...d, label: part.label || d.label, scale, zones: gaugeZones(alerts, scale, shownUnit(part.key, st.draft)), fill: part.color, tints: tintsOf(part.key) };
    });
  }

  // A design that shows a value's peak was chosen for it: without one it keeps the highest.
  function wantPeak(key) {
    const v = st.draft.values.find((x) => x.key === key);
    if (!v || v.peak) return;
    v.peak = 'max';
    toast(`${valueDisplay(key, st.draft, st.cat).label} keeps its highest value now, on every page. Change that in the value list below.`, 'info', 5000);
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

  // The screen the layouts are for (466 x 466, round, until the dashboard has said).
  function screenInfo() {
    return st.layouts?.screen || { w: 466, h: 466, round: true };
  }

  // The shift lights on the screen, all of them on; none when they are switched off.
  function shownLamps() {
    return normalizeShiftLight(st.draft.shiftLight).enabled ? shiftLamps(st.draft.shiftLight, screenInfo()) : [];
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
        unitOf: (key) => shownUnit(key, st.draft),
        gauge: gaugeLook,
        gaugeValues,
        toProfiles: () => navigate('profiles'),
        scaleOf: (key, part) => gaugeScale(key, st.draft, st.cat, part),
        wantPeak,
        limitNote,
        backdrop: (occupied) => lookCard.backdrop(st.selected, occupied),
        pictures: lookCard.pictures,
        maps: {
          start: () => firstMap(st.draft, (key) => !!catalogEntry(key, st.draft, st.cat)?.available),
          changed: (it) => shareRules(st.draft, it),
          notes: (it) => mapNotes(it, mapEntry),
          choices: mapChoices,
          ownUnit: (key) => mapEntry(key).unit,
          whole: () => navigate('logs'),
        },
        defaultLook: () => lookOf(st.draft, pageNow()),
        setDefaultLook: (look) => {
          const stored = storedLook(look);
          delete pageNow().gaugeLook;  // it is for every page, so for this one too
          if (stored) st.draft.gaugeLook = stored;
          else delete st.draft.gaugeLook;
        },
        looks: {
          get: () => ({ page: pageNow().gaugeLook, all: st.draft.gaugeLook }),
          set({ page, all }) {
            for (const [of, look] of [[pageNow(), page], [st.draft, all]]) {
              if (look) of.gaugeLook = look;
              else delete of.gaugeLook;
            }
          },
        },
        after: press.after,
        values: () => st.draft.values.filter((v) => v.enabled !== false)
          .map((v) => ({ key: v.key, label: valueDisplay(v.key, st.draft, st.cat).label })),
        clockStatus: () => api('GET', '/api/time'),
        shiftLights: shownLamps,
        theme: () => themeOf(st.draft, pageNow()),
        helpValues: (key) => differenceChoices(st.draft, st.cat, key).map((e) => ({ key: e.key, label: valueDisplay(e.key, st.draft, st.cat).label })),
        motionNote: () => {
          const m = motionOf(st.device);
          return !m || motionState(m).good ? '' : `${motionState(m).text} See "Motion sensor" at the bottom of this page.`;
        },
      });
    }
    editor.setCustom(page.custom, editorFor !== page.custom);
    editorFor = page.custom;
    return editor.el;
  }

  // A value as a correction map sees it: in its own unit, also when it is off in the value list.
  const mapEntry = (key) => ({ unit: '', available: false, ...catalogEntry(key, st.draft, st.cat), label: valueDisplay(key, st.draft, st.cat).label });

  // What a map can look at: everything in the CAN data, and what is in the value list.
  function mapChoices(now) {
    const keys = new Set([...st.draft.values.map((v) => v.key), ...st.cat.values.filter((v) => v.available).map((v) => v.key), ...(now ? [now] : [])]);
    return [...keys].map((key) => ({ key, ...mapEntry(key) })).filter((e) => e.available || e.key === now)
      .map(({ key, label, available }) => ({ key, label: available ? label : `${label} (no data)` }));
  }

  // The values to fill a gauge with: those that are on and that the CAN data has, or else all that are on.
  function offeredKeys() {
    const on = st.draft.values.filter((v) => v.enabled !== false).map((v) => v.key);
    const live = on.filter((key) => valueDisplay(key, st.draft, st.cat).available !== false);
    return live.length ? live : on;
  }

  // The gallery: the chosen design goes over the whole screen of a new page.
  async function addGaugePage() {
    const offered = offeredKeys();
    const gaugeOn = (design) => fullScreenGauge(design, offered, screenInfo()).items[0];
    const design = await pickFromGallery((id) => {
      const item = gaugeOn(id);
      const { label, unit, decimals } = valueDisplay(item.key, st.draft, st.cat);
      return { ...gaugeLook(item.key, item.look, item), label, unit, decimals, values: () => gaugeValues(item, { sample: true }) };
    });
    const custom = design && fullScreenGauge(design, offered, screenInfo());
    if (!custom || !addPage(st.draft, CUSTOM_ID)) return;
    st.selected = st.draft.pages.length - 1;
    st.draft.pages[st.selected].custom = custom;
    st.preview = null;
    const [item] = custom.items;
    const names = keysOf(item).map((key) => valueDisplay(key, st.draft, st.cat).label);
    if (design === 'peak') wantPeak(item.key);
    const note = design === 'limit' ? limitNote(item.key) : '';
    changed({ values: true });
    toast(`Page ${st.selected + 1}: ${DESIGNS.find((x) => x.value === design).label} with ${names.join(', ')}. Tap the gauge below to change it.${note ? ` ${note}` : ''}`, 'ok', note ? 9000 : 5000);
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
    const pic = screenPreview(sc, [
      svg('rect', { class: 'slot big', x: sc.w * 0.2, y: sc.h * 0.17, width: sc.w * 0.46, height: sc.h * 0.3 }),
      svg('rect', { class: 'slot', x: sc.w * 0.54, y: sc.h * 0.38, width: sc.w * 0.26, height: sc.h * 0.18 }),
      svg('rect', { class: 'slot', x: sc.w * 0.22, y: sc.h * 0.6, width: sc.w * 0.3, height: sc.h * 0.16 }),
      svg('path', { class: 'drag-arrow', d: `M${sc.w * 0.62} ${sc.h * 0.7} l${sc.w * 0.12} ${sc.h * 0.06} m0 0 l-${sc.w * 0.05} 0 m${sc.w * 0.05} 0 l-${sc.w * 0.02} -${sc.h * 0.045}` })]);
    return h('button', {
      class: `layout-card${on ? ' on' : ''}`, 'aria-pressed': String(on),
      onclick: () => { if (!on) useCustom(page, index); },
    }, pic, h('div', { class: 'name' }, 'Your own'), h('div', { class: 'desc' }, 'Drag values in and out and make them bigger or smaller.'));
  }

  function renderAll() {
    renderConflict();
    renderPages();
    renderEditor();
    rulesCard.render();
    valuesCard.render();
    unitsCard.render();
    shiftCard.render();
    startupCard.render();
    lookCard.render();
    screenCard.render();
    motionCard.render();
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
        h('button', { class: 'small', onclick: () => resolve(true) }, 'Use theirs'),
        h('button', { class: 'small', onclick: () => resolve(false) }, 'Keep mine'))));
  }

  async function resolve(useTheirs) {
    try {
      await takeSaved(() => useTheirs);
    } catch (e) {
      toast(e.message, 'bad');
      return;
    }
    if (useTheirs) {
      renderAll();
      schedulePreview();
    } else {  // saving now overwrites theirs with yours
      changed({ values: true, look: true });
      renderConflict();
    }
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
            i === onScreen() ? h('span', { class: 'badge on' }, dirty() ? 'On screen after saving' : byRule() ? `On screen by rule ${byRule().rule}` : 'On screen') : null,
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
      h('p', { class: 'small muted' }, 'The screen shows one page at a time: the one marked On screen. Tap a page to edit it; Show on screen puts it on the screen. The Live tab and the knob change the page too.',
        pageRulesOf(d).length ? ` A rule can show another one for a while; after it page ${d.activePage + 1} comes back.` : null),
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
        }, '+ Add page'),
        h('button', { disabled: d.pages.length >= MAX_PAGES || !offeredKeys().length, onclick: addGaugePage }, '+ Full-screen gauge…'),
        h('button', { onclick: openFile }, 'Open a page from a file…')));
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
      ownColours(page),
      h('div', { class: 'page-preview screen-stack' }, lookCard.backdrop(i, occupiedOf(pv)), previewSvg(pv, lay)),
    ];
    if (pv && pv.error) parts.push(h('p', { class: 'small muted' }, `Preview not available: ${pv.error}`));
    // The dashboard only knows the values that are saved.
    const later = pv?.slots && Array.isArray(page.assign) ? page.assign.filter((key, s) => key && pv.slots[s] && !pv.slots[s].key) : [];
    if (later.length) parts.push(h('p', { class: 'small muted' }, `${later.map((key) => valueDisplay(key, d, st.cat).label).join(', ')}: in the picture after Save.`));
    if (pv && pv.fallback) {
      parts.push(h('div', { class: 'banner banner-warn', style: { margin: '10px 0' } },
        `This layout does not fit the screen; the dashboard shows ${layoutName(pv.layout)} instead.`));
    }

    parts.push(...layoutChoice(page, i));

    // Value assignment
    parts.push(h('h3', null, 'Values on this page'));
    const auto = page.assign === 'auto';
    const choose = switchRow('Choose automatically', auto, (on) => {
      setAuto(page, on, currentKeys.length ? currentKeys : new Array(slotCount).fill(''));
      changed();
    }, 'Fills the places in the order of the value list, each with the value it suits best.');
    choose.querySelector('input').disabled = auto && !currentKeys.length;  // which they are now is not known yet
    parts.push(choose);
    if (lay) {
      parts.push(h('div', { class: 'field' }, h('span', null, 'Show values as'),
        segmented(PAGE_STYLES, commonStyle(page, slotCount), (style) => { setAllStyles(page, style, slotCount); changed(); }),
        h('div', { class: 'small muted', style: { marginTop: '4px' } },
          'Numbers as before, analog gauges with a needle, or gauges with the number in them. Each place below can have its own. The gauges have the default look: on a "Your own" page you choose a design and colours for each gauge, and "Make this the default look" there sets it for these.')));
      const isNumber = (s) => slotStyle(page, s) === 'number';
      if (lay.slots.some((_, s) => isNumber(s))) {
        parts.push(h('div', { class: 'field' }, h('span', null, 'Labels of the numbers'),
          segmented(LABEL_ALIGNS, commonAlign(page, slotCount, isNumber), (align) => { setAllAligns(page, align, slotCount); changed(); },
            { label: 'Labels of the numbers' }),
          h('div', { class: 'small muted', style: { marginTop: '4px' } }, 'Where the name goes, above its number. Each place below can have its own.')));
      }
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
          ? h('option', { value: key, selected: true }, unofferedLabel(valueDisplay(key, d, st.cat))) : null);
        const cur = slotStyle(page, s);
        const styleSel = h('select', {
          class: 'style-select', 'aria-label': `How ${slotLabel(slot.name, slot.kind)} shows its value`,
          onchange: () => { setSlotStyle(page, s, styleSel.value); changed(); },
        }, STYLES.map((o) => h('option', { value: o.value, selected: o.value === cur }, o.label)));
        const name = slotLabel(slot.name, slot.kind);
        parts.push(h('div', { class: 'field' },
          h('div', { class: 'row between slot-head' }, h('span', null, name),
            isNumber(s) ? segmented(LABEL_ALIGNS, slotAlign(page, s), (align) => { setSlotAlign(page, s, align); changed(); },
              { icons: true, label: `Label of ${name}` }) : null),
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
          // The bar is that of the main value: in its unit, when one was chosen.
          const unit = s.key === 'barMin' || s.key === 'barMax' ? shownUnit(auto ? currentKeys[0] : (page.assign || [])[0], d) : null;
          const whole = s.type === 'int' && !unit;
          const input = h('input', {
            type: 'number', min: s.min, max: s.max, step: whole ? 1 : 0.1,
            value: String(unit ? Number(shownNumber(unit, cur).toFixed(unit.decimals + 1)) : cur),
            onchange: () => {
              let v = Number(input.value);
              if (!Number.isFinite(v)) v = shownNumber(unit, s.default);
              v = ownNumber(unit, Math.max(s.min, Math.min(s.max, whole ? Math.round(v) : v)));
              page.settings = { ...page.settings, [s.key]: v };
              changed();
            },
          });
          parts.push(field(unit ? `${s.label} (${unit.text})` : `${s.label} (${s.min} to ${s.max})`, input));
        }
      }
    }
    replace(editorHost, h('div', { class: 'stack' }, parts));
  }

  // The page that a rule put on the screen: { rule, page }, or null. In a draft the pages may have
  // moved, and what counts there is the page that was chosen.
  const byRule = () => (dirty() ? null : ruleNow);
  const onScreen = () => (byRule() ? byRule().page : st.draft.activePage);

  // The button that puts the page on the screen. By itself, so that a page that switches does not
  // draw the editor again under someone's finger.
  function renderShow() {
    const i = st.selected;
    replace(showHost, i === onScreen() && !dirty()
      ? h('button', { class: 'small', disabled: true, title: 'The screen shows this page now' }, 'On screen now')
      : h('button', { class: 'small', onclick: () => showOnScreen(i) }, 'Show on screen'));
  }

  function pageHeader(page, i) {
    const d = st.draft;
    renderShow();
    return h('div', { class: 'row between' },
      h('h2', null, `Page ${i + 1}`),
      h('div', { class: 'row' },
        showHost,
        h('button', { class: 'small', onclick: (e) => savePage({ st, toast, screenInfo }, i, e.currentTarget) }, 'Save as a file'),
        h('button', {
          class: 'small danger', disabled: d.pages.length <= 1,
          onclick: async () => {
            const rules = rulesOfPage(d, i);
            const gone = rules.length ? ` So ${rules.length > 1 ? `are rules ${rules.join(', ')}, which show` : `is rule ${rules[0]}, which shows`} it by itself.` : '';
            if (!(await ask({ title: `Delete page ${i + 1}?`, body: `Its layout and value choices are removed when you save.${gone}`, ok: 'Delete', danger: true }))) return;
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

  // A page from a file can have the colours and the gauges of the dashboard that it was made on.
  function ownColours(page) {
    if (!page.theme && !page.gaugeLook) return null;
    return h('div', { class: 'banner banner-info', style: { margin: '12px 0 0' } },
      `This page came from a file and keeps ${[page.theme ? 'its own colours' : '', page.gaugeLook ? 'its own default look for gauges' : ''].filter(Boolean).join(' and ')}. "Background and colours" does not change them.`,
      h('div', { class: 'row' }, h('button', {
        class: 'small',
        onclick: () => {
          delete page.theme;
          delete page.gaugeLook;
          changed({ look: true });
        },
      }, 'Use mine instead')));
  }

  function renderCustomEditor(page, i) {
    replace(editorHost, h('div', { class: 'stack' },
      pageHeader(page, i),
      ownColours(page),
      customEditor(page),
      ...layoutChoice(page, i)));
  }

  function previewSvg(pv, lay) {
    const sc = (pv && pv.screen) || screenInfo();
    const kids = [];
    if (pv && pv.status) kids.push(svg('rect', { class: 'status', x: pv.status.x, y: pv.status.y, width: pv.status.w, height: pv.status.h }));
    for (const [i, s] of ((pv && pv.slots) || []).entries()) {
      if (!s.rect) continue;
      const r = s.rect;
      const dial = s.key && hasDial(s.style) ? gaugeFor(s, r) : null;
      const cls = `slot${s.kind === 'big' ? ' big' : ''}${s.key ? '' : ' empty'}${s.key && !s.available ? ' missing' : ''}${dial ? ' dial' : ''}`;
      kids.push(svg('rect', { class: cls, x: r.x + 2, y: r.y + 2, width: Math.max(0, r.w - 4), height: Math.max(0, r.h - 4) }));
      const size = Math.max(14, Math.min(s.kind === 'big' ? 44 : 26, r.h / 3, r.w / 7));
      if (dial) {
        kids.push(dial);
      } else if (s.key) {
        const { peak } = valueDisplay(s.key, st.draft, st.cat);
        kids.push(numberSvg(r, r.y + r.h / 2, size, { label: s.label, peak, unit: s.unit }, slotAlign(st.draft.pages[st.selected], i)));
      }
    }
    if (pv) kids.push(lampsSvg(shownLamps()));
    if (!pv && lay) kids.push(svg('text', { x: sc.w / 2, y: sc.h / 2, class: 'unit' }, 'Loading preview…'));
    return screenPreview(sc, kids.flat(), 'Preview of the page');
  }

  // A slot's dial in the preview, or null when it is too small for one (the screen then
  // shows the number).
  function gaugeFor(s, r) {
    const look = gaugeLook(s.key);
    const disp = valueDisplay(s.key, st.draft, st.cat);
    return gaugeSvg(r, { style: s.style, ...look, label: s.label, unit: s.unit, decimals: disp.decimals, peak: disp.peak });
  }

  function layoutSvg(l) {
    const kids = [];
    (l.preview || []).forEach((r, i) => {
      if (!r || !r.w) return;
      const big = l.slots[i] && l.slots[i].kind === 'big';
      kids.push(svg('rect', { class: `slot${big ? ' big' : ''}`, x: r.x + 4, y: r.y + 4, width: Math.max(0, r.w - 8), height: Math.max(0, r.h - 8) }));
    });
    return screenPreview(screenInfo(), kids);
  }

  function renderSaveBar() {
    saveBar.update(dirty(), {
      text: 'Unsaved changes', busy: st.saving, saving: st.saving, onDiscard: discard, onSave: () => save(),
    });
  }

  // ---- start -------------------------------------------------------------------------

  replace(pagesHost, h('p', { class: 'muted' }, 'Loading the screen settings…'));
  await loadAll();
  renderAll();
  schedulePreview();

  // Someone else changed the screen (knob, another phone, console): follow it.
  const off = live.on((msg) => {
    if (msg.t !== 'live') return;
    if ((msg.rule || 0) !== (ruleNow?.rule || 0) || (msg.rule && msg.page !== ruleNow.page)) {
      ruleNow = msg.rule ? { rule: msg.rule, page: msg.page } : null;
      renderPages();
      renderShow();
    }
    if (msg.gen !== st.gen) followServer(msg.pg);
  });
  const onVisible = () => { if (document.visibilityState === 'visible') followServer(); };
  document.addEventListener('visibilitychange', onVisible);

  return () => {
    gone = true;
    press.stop();
    for (const stop of listening) stop();
    off();
    document.removeEventListener('visibilitychange', onVisible);
    saveBar.remove();
    view.inert = false;
    if (dirtyNow === dirty) dirtyNow = () => false;  // another one can be open by now
  };
}
