// Editor of a custom page (Display tab, layout "Your own"): the screen with its items.
//  - Drag an item to move it, a corner of the selected item (an end of a line) to resize it.
//  - Drag a value (or the CAN status, the clock or a line) from the list below onto the screen
//    to add it (or tap it), and an item off the screen to remove it.
//  - A value added is asked "Show as": the number or one of the gauge designs (the last
//    choice is preselected; tapping beside the question gives the number).
//  - Easy mode snaps to a grid and keeps items apart and on the screen; Advanced places
//    freely and lets items overlap (later ones on top).
// It edits `custom` (a page's "custom" in the draft) in place and calls onChange().

import { ask, field, focusOn, h, modal, replace, segmented, svg, switchRow } from '../ui.js';
import { designTiles, lookPanel } from './look_editor.js';
import { DESIGNS, DESIGN_PARTS, normalizeLook, partColor, sameLook } from '../model/gauge_design.js';
import { clockText } from '../model/clock.js';
import { STYLES, designOf, designValues, gaugeGeometry, hasDial } from '../model/gauge.js';
import { placesOnScale } from '../model/gauge_plate.js';
import { filledParts, fitParts, keysOf, normalizeParts } from '../model/gauge_values.js';
import { LABEL_ALIGNS, normalizeAlign } from '../model/label_align.js';
import { unofferedLabel } from '../model/screen.js';
import { ownNumber, shownNumber } from '../profile/units.js';
import { ICONS } from '../model/item_icons.js';
import { gaugeSvg } from './gauge_svg.js';
import { NEW_ICON, NEW_TEXT, artParts, artSvg, choosePicture } from './item_art.js';
import { gMeterParts, gMeterSvg, newGMeter } from './item_gmeter.js';
import { graphParts, graphSvg, newGraph } from './item_graph.js';
import { mapParts, mapSvg } from './item_map.js';
import { lampsSvg, numberSvg, screenShape } from './screen_svg.js';
import {
  LINE_THICKNESS, MAX_ITEMS, MAX_OF, clampFree, cell, defaultRect, endedAt, fitsEasy, freeSpot, gridLines, handlesOf, hasClock,
  hasGMeter, hasProblems, hasStatus, isArt, isFull, isLine, isVertical, lower, minSize, moved, nearestFit, newLine, normalizeItem, problems,
  raise, resized, thicknessOf, tidyForEasy, withThickness,
} from '../model/custom_layout.js';

const CHOICE_KEY = 'canchecked.showAs';  // the last "Show as" choice for a value added

function lastChoice() {
  try {
    const v = localStorage.getItem(CHOICE_KEY);
    return v === 'number' || DESIGNS.some((d) => d.value === v) ? v : 'number';
  } catch {
    return 'number';
  }
}

function rememberChoice(v) {
  try {
    localStorage.setItem(CHOICE_KEY, v);
  } catch {
    // storage blocked: the number is preselected next time
  }
}
const TAP_PX = 4;      // canvas pixels a pointer may move and still count as a tap
const LINE_GRIP = 32;  // canvas pixels across a line that take hold of it
const UNDO_MAX = 30;

// `clockStatus()`: a promise of GET /api/time, for the clock's panel. `gauge(key, look, item)`:
// the scale, zones, theme and look of a value's dial, and where the item puts its limits.
// `gaugeValues(item, { sample })`: the values of a gauge with more than one, for its picture, or for that of a design to choose
// from (`sample`: none is left out); `toProfiles()`: opens the Profiles tab; `scaleOf(key, part)`: the scale of one of them. `shiftLights()`: the lights on the screen (shiftLamps). `backdrop(occupied)`: the page's background
// (an element to put behind the items; occupied: where the items are, in screen pixels).
// `theme()`: the theme colours. `motionNote()`: what the motion sensor needs before a G-meter works, or ''.
// `helpValues(key)`: the values that the dashed line of a graph of `key` can follow, { key, label }.
// `maps`: what a correction map needs, { start(): a new one, changed(item), notes(item): mapNotes(), choices(now): { key, label }
// of the values it can look at, ownUnit(key), whole(): shows the whole map }; without it none can be placed.
// `pictures`: the uploaded pictures, { screen(), list(), version(id), freePlace(), uploaded(id) } (display_look.js); without
// it none can be placed.
// `defaultLook()` / `setDefaultLook(look)`: the default look (display.json "gaugeLook") of
// every gauge without a look of its own, on every page; `looks.get()` / `looks.set(them)`: what that changes, for Undo.
// `after(fn)`: of ui.js createPressWatch(). `wantPeak(key)`: a design is chosen that
// shows the value's peak. `limitNote(key)`: what to say with the design Limit when it has nothing to mark, or ''.
export function createLayoutEditor({
  screen, toast, onChange, describe, unitOf = () => null, values, clockStatus, shiftLights = () => [], gauge = () => null,
  gaugeValues = () => [], toProfiles = null, scaleOf = () => ({ min: 0, max: 100 }),
  backdrop = () => null, defaultLook = () => ({ design: 'classic' }), setDefaultLook = () => {}, looks = { get: () => undefined, set: () => {} },
  after = (fn) => fn(),
  wantPeak = () => {}, limitNote = () => '', theme = () => ({}), motionNote = () => '', helpValues = () => [], maps = null, pictures = null,
}) {
  // Items are in the page's own canvas size (the screen it was made on); the dashboard
  // scales them to the screen it has.
  let W = screen.w;
  let H = screen.h;
  const round = !!screen.round;
  let custom = null;
  let selected = -1;
  let drag = null;        // a move, resize or new item in progress
  let undo = [];
  let afterDrag = null;   // a render the page asked for during a drag
  const foldsOpen = new Set();  // which parts of the panel of the selected item are shown, such as 'look'
  const partsOpen = new Set();  // and the label and scale of which of its values
  let picking = false;    // a colour is being picked or a slider dragged (one undo step for all of it)

  const svgEl = svg('svg', { class: 'preview editor', viewBox: `0 0 ${W} ${H}`, role: 'img', 'aria-label': 'Your page: drag to move, drag a corner to resize' });
  const outsideNote = h('div', { class: 'drop-out', hidden: true }, 'Release to remove');
  const stage = h('div', { class: 'editor-stage' }, svgEl, outsideNote);
  const toolbar = h('div', { class: 'row between editor-toolbar' });
  const help = h('p', { class: 'small muted' });
  const palette = h('div', { class: 'palette' });
  const panel = h('div', { class: 'stack' });
  const warnings = h('div');
  const el = h('div', { class: 'stack layout-editor' }, toolbar, help, stage, warnings,
    h('h3', null, 'Add'), palette, panel);

  // ---- edits ---------------------------------------------------------------------------

  // `looks`: for a step that changes the default look too.
  function remember(before) {
    undo.push(JSON.stringify({ custom, looks: before }));
    if (undo.length > UNDO_MAX) undo.shift();
  }

  function commit() {
    picking = false;
    onChange();
    let drawn = false;
    after(() => { drawn = true; renderAll(); });
    if (!drawn) renderSvg();
  }

  // An edit with the panel of the selected item: done at once, or live while a colour is being
  // picked or a slider dragged, where only the picture follows; edit() ends that.
  function edit(fn, before) {
    if (!picking) remember(before);
    fn();
    commit();
  }

  // An edit with a slider that the keys move: it is drawn again, and keeps them.
  function editFrom(fn) {
    const at = document.activeElement?.dataset?.look;
    edit(fn);
    if (at) focusOn(panel.querySelector(`[data-look="${at}"]`));
  }

  function live(fn) {
    if (!picking) {
      remember();
      renderToolbar();  // Undo
    }
    picking = true;
    fn();
    onChange();
    renderSvg();
  }

  function setMode(mode) {
    if (mode === custom.mode) return;
    if (mode === 'free') {
      remember();
      custom.mode = 'free';
      commit();
      return;
    }
    if (!hasProblems(custom, round)) {
      remember();
      custom.mode = 'easy';
      commit();
      return;
    }
    const t = tidyForEasy(custom, round);
    if (t.failed.length) {
      toast('There is not enough room for every item in Easy mode. Remove some first, or stay in Advanced.', 'bad', 6000);
      return;
    }
    const n = t.moved.length;
    const names = t.moved.map((i) => itemName(custom.items[i], false)).join(', ');
    ask({
      title: 'Tidy up for Easy mode?',
      body: `In Easy mode nothing overlaps and everything stays on the screen. ${n === 1 ? 'One item gets' : `${n} items get`} a new place, smaller if needed: ${names}.`,
      ok: 'Tidy up',
    }).then((ok) => {
      if (!ok || custom.mode === 'easy') return;
      remember();
      custom.mode = 'easy';
      custom.items = t.custom.items;
      commit();
    });
  }

  function addItem(item, rect) {
    if (isFull(custom, item)) {
      toast(fullText(item), 'bad');
      return;
    }
    remember();
    custom.items.push(normalizeItem({ ...item, ...rect }));
    selected = custom.items.length - 1;
    commit();
  }

  const NAMES = { line: 'lines', graph: 'graphs', map: 'maps', text: 'texts', icon: 'icons', picture: 'pictures' };
  const fullText = (item) => (item.type in NAMES
    ? `A page holds at most ${MAX_OF[item.type]} ${NAMES[item.type]}.` : `A page holds at most ${MAX_ITEMS} items.`);

  // Where a new item goes when tapped, or dropped where it does not fit.
  function placeFor(item, near) {
    const size = defaultRect(custom, item);
    if (custom.mode === 'free') {
      const p = near || { x: W / 2, y: H / 2 };
      return clampFree({ x: p.x - size.w / 2, y: p.y - size.h / 2, w: size.w, h: size.h }, custom, item);
    }
    return freeSpot(custom, size, round, item, near);
  }

  function removeItem(i) {
    remember();
    const it = custom.items[i];
    custom.items.splice(i, 1);
    selected = -1;
    commit();
    toast(`${itemName(it)} removed. Undo brings it back.`, 'info');
  }

  function itemName(it, start = true) {
    if (it.type === 'status') return start ? 'The CAN status' : 'the CAN status';
    if (it.type === 'clock') return start ? 'The clock' : 'the clock';
    if (it.type === 'gmeter') return start ? 'The G-meter' : 'the G-meter';
    if (it.type === 'graph') return `${start ? 'The' : 'the'} graph of ${describe(it.key).label}`;
    if (it.type === 'map') return start ? 'The map' : 'the map';
    if (isLine(it)) return start ? 'The line' : 'a line';
    if (isArt(it)) return it.type === 'text' ? `${start ? 'The' : 'the'} text "${it.text}"` : `${start ? 'The' : 'the'} ${it.type}`;
    return describe(it.key).label;
  }

  // Above the panel of the selected item.
  function titleOf(it) {
    if (it.type === 'status') return 'CAN status line';
    if (it.type === 'clock') return 'Clock';
    if (it.type === 'gmeter') return 'G-meter';
    if (it.type === 'graph') return `Graph of ${describe(it.key).label}`;
    if (it.type === 'map') return 'Correction map';
    if (isLine(it)) return isVertical(it) ? 'Vertical line' : 'Horizontal line';
    if (it.type === 'text') return 'Text';
    if (it.type === 'icon') return `Icon: ${ICONS[it.icon].label}`;
    if (it.type === 'picture') return `Picture ${it.file}`;
    return describe(it.key).label;
  }

  // ---- pointer handling ------------------------------------------------------------------

  function toCanvas(e) {
    const b = svgEl.getBoundingClientRect();
    return { x: ((e.clientX - b.left) * W) / b.width, y: ((e.clientY - b.top) * H) / b.height, inside: e.clientX >= b.left && e.clientX <= b.right && e.clientY >= b.top && e.clientY <= b.bottom };
  }

  let frame = 0;
  function renderSoon() {
    if (frame) return;
    frame = requestAnimationFrame(() => {
      frame = 0;
      renderSvg();
    });
  }

  svgEl.addEventListener('pointerdown', (e) => {
    if (drag || e.button > 0) return;
    const handle = e.target.closest('[data-corner]');
    const g = e.target.closest('[data-item]');
    if (!handle && !g) {
      if (selected >= 0) {
        selected = -1;
        renderAll();
      }
      return;
    }
    e.preventDefault();
    const index = Number((handle || g).dataset.item);
    const it = custom.items[index];
    svgEl.setPointerCapture(e.pointerId);
    drag = {
      kind: handle ? 'resize' : 'move', corner: handle ? handle.dataset.corner : null, index, item: it,
      start: { x: it.x, y: it.y, w: it.w, h: it.h }, p0: toCanvas(e), rect: null, valid: true, outside: false,
      pointerId: e.pointerId, moved: false,
    };
    if (selected !== index) {
      selected = index;
      renderAll();
    }
  });

  svgEl.addEventListener('pointermove', (e) => {
    if (!drag || drag.kind === 'new' || e.pointerId !== drag.pointerId) return;
    const p = toCanvas(e);
    const dx = p.x - drag.p0.x;
    const dy = p.y - drag.p0.y;
    if (!drag.moved && Math.hypot(dx, dy) < TAP_PX) return;
    drag.moved = true;
    drag.rect = lineRoom(drag.index, drag.kind === 'move'
      ? moved(drag.start, dx, dy, custom, custom.mode, drag.item)
      : resized(drag.start, drag.corner, dx, dy, custom, custom.mode, drag.item), drag.item, drag.corner);
    drag.outside = drag.kind === 'move' && !p.inside;
    drag.valid = custom.mode === 'free' || fitsEasy(custom, drag.index, drag.rect, round, drag.item);
    renderSoon();
  });

  // A line being dragged shows how it will lie: in Easy mode it gets shorter where something is in
  // its way. `corner`: the end that is dragged. Other items stay as they are.
  function lineRoom(index, rect, item, corner) {
    if (custom.mode === 'free' || !isLine(item)) return rect;
    return (corner ? endedAt(custom, index, rect, corner, round, item) : nearestFit(custom, index, rect, round, item)) || rect;
  }

  function endDrag(e, cancelled) {
    if (!drag || drag.kind === 'new' || e.pointerId !== drag.pointerId) return;
    const d = drag;
    drag = null;
    if (svgEl.hasPointerCapture(e.pointerId)) svgEl.releasePointerCapture(e.pointerId);
    if (!cancelled && d.moved) {
      if (d.outside) {
        removeItem(d.index);
      } else {
        const rect = d.valid ? d.rect : nearestFit(custom, d.index, d.rect, round, d.item);
        if (rect) {
          remember();
          Object.assign(custom.items[d.index], rect);
          commit();
        } else {
          toast('No room there: items cannot overlap or stick out in Easy mode.', 'info');
        }
      }
    }
    renderAll();
    runAfterDrag();
  }
  svgEl.addEventListener('pointerup', (e) => endDrag(e, false));
  svgEl.addEventListener('pointercancel', (e) => endDrag(e, true));

  // Dragging a new value from the list onto the screen.
  function startNew(e, item, chip) {
    if (drag || e.button > 0) return;
    e.preventDefault();
    chip.setPointerCapture(e.pointerId);
    const ghost = h('div', { class: 'drag-ghost', hidden: true }, chip.textContent);
    document.body.append(ghost);
    drag = { kind: 'new', item, chip, ghost, pointerId: e.pointerId, x0: e.clientX, y0: e.clientY, moved: false, rect: null, valid: false, over: false };
  }

  function moveNew(e) {
    if (!drag || drag.kind !== 'new' || e.pointerId !== drag.pointerId) return;
    if (!drag.moved && Math.hypot(e.clientX - drag.x0, e.clientY - drag.y0) < 6) return;
    drag.moved = true;
    drag.ghost.hidden = false;
    drag.ghost.style.left = `${e.clientX}px`;
    drag.ghost.style.top = `${e.clientY}px`;
    const p = toCanvas(e);
    drag.over = p.inside;
    if (p.inside) {
      const size = defaultRect(custom, drag.item);
      const start = { x: p.x - size.w / 2, y: p.y - size.h / 2, w: size.w, h: size.h };
      drag.rect = lineRoom(-1, moved(start, 0, 0, custom, custom.mode, drag.item), drag.item);
      drag.valid = custom.mode === 'free' || fitsEasy(custom, -1, drag.rect, round, drag.item);
    } else {
      drag.rect = null;
    }
    renderSoon();
  }

  function endNew(e, cancelled) {
    if (!drag || drag.kind !== 'new' || e.pointerId !== drag.pointerId) return;
    const d = drag;
    drag = null;
    d.ghost.remove();
    if (d.chip.hasPointerCapture(e.pointerId)) d.chip.releasePointerCapture(e.pointerId);
    if (!cancelled) {
      if (!d.moved) place(d.item, null, null);
      else if (d.over && d.rect) place(d.item, d.valid ? d.rect : null, { x: d.rect.x + d.rect.w / 2, y: d.rect.y + d.rect.h / 2 });
    }
    renderAll();
    runAfterDrag();
  }

  // Adds `item` at `rect` (a valid place for a number) or where there is room near `near`.
  // A value is asked first how it is shown.
  async function place(item, rect, near) {
    let it = item;
    if (item.type === 'value') {
      const choice = await chooseShow(item);
      if (choice !== 'number') {
        it = { ...item, style: 'both' };
        // The design of the default look: the gauge follows the default look (and its colours).
        if (choice !== normalizeLook(defaultLook()).design) giveDesign(it, choice);
        if (choice === 'peak') wantPeak(item.key);
        rect = null;  // a gauge gets a square place
      }
    }
    if (item.type === 'picture') {
      const spot = rect || placeFor(item, near);
      if (!spot) {
        toast('No free room on the screen. Make items smaller, or use Advanced.', 'info', 5000);
        return;
      }
      const file = await choosePicture({ w: (spot.w * screen.w) / W, h: (spot.h * screen.h) / H }, pictures);
      if (!file) return;
      it = { ...item, file };
    }
    const at = rect || placeFor(it, near);
    if (at) addItem(it, at);
    else toast('No free room on the screen. Make items smaller, or use Advanced.', 'info', 5000);
  }

  // What the previews of the designs show for value `key` (look_editor.js), and in the ones with more
  // values for those that it would get (giveDesign()).
  function sampleOf(key, item = null) {
    const { label, unit, decimals } = describe(key);
    const withDesign = (design) => giveDesign({ ...item, type: 'value', key }, design);
    return { ...gauge(key, null, item), label, unit, decimals, values: (design) => gaugeValues(withDesign(design), { sample: true }) };
  }

  // Gives a gauge another design. One with more values gets the ones that suit it, but for those that
  // the gauge had already.
  function giveDesign(it, design) {
    it.look = { design };
    if (designValues(design) > 1) {
      it.style = 'both';
      it.parts = fitParts(design, it.key, it.parts, values().filter((v) => describe(v.key).available !== false).map((v) => v.key));
    } else {
      delete it.parts;
    }
    return it;
  }

  // "Show as": the number or a gauge design. Resolves to "number" or a design id; tapping
  // beside it (or Escape) is the number.
  function chooseShow(item) {
    const last = lastChoice();
    const sample = sampleOf(item.key);
    return modal(`Show ${sample.label} as`, 'number', (done) => {
      const tiles = designTiles(last, sample, done, { number: true });
      return {
        body: [tiles, h('p', { class: 'small muted' }, 'A number, or a gauge in one of these designs. You can change it later under "Show as", and its colours under "Colours and options".')],
        focus: () => (tiles.querySelector('.on') || tiles.querySelector('button')).focus(),
      };
    }).then((v) => {
      rememberChoice(v);
      return v;
    });
  }

  function runAfterDrag() {
    if (!afterDrag) return;
    const fn = afterDrag;
    afterDrag = null;
    fn();
  }

  // ---- rendering ------------------------------------------------------------------------

  function renderAll() {
    renderToolbar();
    renderSvg();
    renderWarnings();
    renderPalette();
    renderPanel();
  }

  function renderToolbar() {
    replace(toolbar,
      segmented([{ value: 'easy', label: 'Easy' }, { value: 'free', label: 'Advanced' }], custom.mode, setMode),
      h('button', {
        class: 'small', disabled: !undo.length,
        onclick: () => {
          const prev = undo.pop();
          if (!prev) return;
          const step = JSON.parse(prev);
          Object.assign(custom, step.custom);
          if (step.looks) looks.set(step.looks);
          if (maps) for (const it of custom.items) if (it.type === 'map') maps.changed(it);
          selected = Math.min(selected, custom.items.length - 1);
          commit();
        },
      }, 'Undo'));
    help.textContent = custom.mode === 'free'
      ? 'Place and size freely. Items may overlap: the later one is drawn on top and its background is see-through. Forward and Backward change the order.'
      : 'Drag to move, drag a corner of the selected item (or an end of a line) to resize. Everything snaps to a grid, nothing overlaps and all stays on the screen. Drag an item off the screen to remove it.';
  }

  function textSize(r, big) {
    return Math.max(12, Math.min(big ? 44 : 26, r.h / 3, r.w / 7));
  }

  function itemSvg(it, i, r, cls) {
    const big = it.type === 'value' && it.big;
    const kids = [];
    if (it.type === 'status') {
      kids.push(svg('rect', { class: `status-item ${cls}`, x: r.x + 1, y: r.y + 1, width: Math.max(0, r.w - 2), height: Math.max(0, r.h - 2) }));
      const size = Math.max(10, Math.min(r.h * 0.6, r.w / 8));
      kids.push(svg('circle', { class: 'dot', cx: r.x + r.w / 2 - size * 2.4, cy: r.y + r.h / 2, r: size * 0.3 }));
      kids.push(svg('text', { x: r.x + r.w / 2 + size * 0.4, y: r.y + r.h / 2, style: `font-size:${size}px` }, 'CAN status'));
    } else if (it.type === 'clock') {
      kids.push(svg('rect', { class: `clock-item ${cls}`, x: r.x + 1, y: r.y + 1, width: Math.max(0, r.w - 2), height: Math.max(0, r.h - 2) }));
      const now = new Date();
      const text = clockText(now.getHours(), now.getMinutes(), now.getSeconds(), it);
      // As the firmware: as large as fits, for the widest text it can show.
      const widest = it.hour12 ? (it.seconds ? 11 : 8) : (it.seconds ? 8 : 5);
      const size = Math.max(10, Math.min(r.h * 0.75, (r.w * 0.92) / (widest * 0.62)));
      kids.push(svg('text', { class: 'clock-text', 'data-clock': i, x: r.x + r.w / 2, y: r.y + r.h / 2, style: `font-size:${size}px` }, text));
    } else if (it.type === 'gmeter') {
      kids.push(svg('rect', { class: `slot dial ${cls}`, x: r.x + 1, y: r.y + 1, width: Math.max(0, r.w - 2), height: Math.max(0, r.h - 2) }));
      kids.push(gMeterSvg(r, it, theme(), describe('g_total')) || svg('text', { x: r.x + r.w / 2, y: r.y + r.h / 2, style: 'font-size:14px' }, 'Too small'));
    } else if (it.type === 'graph') {
      const d = describe(it.key);
      const unit = unitOf(it.key);
      kids.push(svg('rect', { class: `slot dial${d.available && !d.off ? '' : ' missing'} ${cls}`, x: r.x + 1, y: r.y + 1, width: Math.max(0, r.w - 2), height: Math.max(0, r.h - 2) }));
      kids.push(graphSvg(r, it, theme(), d, gauge(it.key)?.scale || { min: 0, max: 100 }, (v) => shownNumber(unit, v))
        || svg('text', { x: r.x + r.w / 2, y: r.y + r.h / 2, style: 'font-size:14px' }, 'Too small'));
    } else if (it.type === 'map') {
      kids.push(svg('rect', { class: `slot dial ${cls}`, x: r.x + 1, y: r.y + 1, width: Math.max(0, r.w - 2), height: Math.max(0, r.h - 2) }));
      kids.push(mapSvg(r, it, theme(), mapValue) || svg('text', { x: r.x + r.w / 2, y: r.y + r.h / 2, style: 'font-size:14px' }, 'Too small'));
    } else if (isArt(it)) {
      kids.push(svg('rect', { class: `slot art ${cls}`, x: r.x + 1, y: r.y + 1, width: Math.max(0, r.w - 2), height: Math.max(0, r.h - 2) }));
      if (it.type !== 'picture' || (pictures && it.file !== '0')) kids.push(artSvg(r, it, pictures, pictureCame));
    } else if (isLine(it)) {
      const around = (n) => ({ x: r.x - n, y: r.y - n, width: r.w + 2 * n, height: r.h + 2 * n });
      kids.push(svg('rect', { class: 'line-grip', ...around(Math.max(0, (LINE_GRIP - thicknessOf(r)) / 2)) }));
      kids.push(svg('rect', { class: `line-item${cls.includes('ghost-src') ? ' ghost-src' : ''}`, ...around(0), fill: it.color, 'clip-path': round ? 'url(#editor-screen)' : null }));
      if (cls) kids.push(svg('rect', { class: `line-frame ${cls}`, ...around(6) }));
    } else {
      const d = describe(it.key);
      const look = hasDial(it.style) ? gauge(it.key, it.look, it) : null;
      const dial = look ? gaugeSvg(r, { style: it.style, ...look, label: d.label, unit: d.unit, decimals: d.decimals, peak: d.peak, empty: 'No values' }) : null;
      kids.push(svg('rect', { class: `slot${big ? ' big' : ''}${d.available && !d.off ? '' : ' missing'}${dial ? ' dial' : ''} ${cls}`, x: r.x + 1, y: r.y + 1, width: Math.max(0, r.w - 2), height: Math.max(0, r.h - 2) }));
      if (dial) return svg('g', { 'data-item': i, class: 'item' }, kids, dial);
      const size = textSize(r, big);
      const barH = it.bar ? Math.max(6, r.h * 0.1) : 0;
      const cy = r.y + (r.h - barH) / 2;
      kids.push(...numberSvg(r, cy, size, d, normalizeAlign(it.labelAlign)));
      if (barH) kids.push(svg('rect', { class: 'bar', x: r.x + r.w * 0.06, y: r.y + r.h - barH - 2, width: r.w * 0.88, height: barH }));
    }
    return svg('g', { 'data-item': i, class: 'item' }, kids);
  }

  // How a value is shown on a map; one that is not chosen: "--".
  function mapValue(key) {
    const unit = unitOf(key);
    const { label, unit: text, decimals } = key ? describe(key) : { label: '--', unit: '', decimals: 1 };
    return { label, unit: text, decimals, ownUnit: maps?.ownUnit(key) || '', shown: (v) => shownNumber(unit, v) };
  }

  // A picture that is shown has come from the dashboard.
  function pictureCame() {
    renderSoon();
    if (selected >= 0 && custom.items[selected]?.type === 'picture' && !picking) renderPanel();
  }

  function handlesSvg(i, r) {
    const size = Math.max(14, Math.min(W, H) * 0.035);
    return handlesOf(r).map((c) => {
      const cx = r.x + (c.includes('w') ? 0 : c.includes('e') ? r.w : r.w / 2);
      const cy = r.y + (c.includes('n') ? 0 : c.includes('s') ? r.h : r.h / 2);
      return svg('g', { 'data-corner': c, 'data-item': i, class: 'handle' },
        svg('circle', { class: 'hit', cx, cy, r: size * 2 }), svg('circle', { cx, cy, r: size * 0.7 }));
    });
  }

  // The clock on the screen keeps time while the editor is on the page.
  let ticker = 0;
  function tick() {
    if (!el.isConnected) {
      clearInterval(ticker);
      ticker = 0;
      return;
    }
    const now = new Date();
    for (const t of svgEl.querySelectorAll('[data-clock]')) {
      const it = custom.items[Number(t.dataset.clock)];
      if (it && it.type === 'clock') t.textContent = clockText(now.getHours(), now.getMinutes(), now.getSeconds(), it);
    }
  }

  function renderSvg() {
    if (!ticker && hasClock(custom)) ticker = setInterval(tick, 1000);
    const kids = [];
    kids.push(screenShape(W, H, round));
    // The round screen cuts off a line that sticks out of it.
    if (round) kids.push(svg('clipPath', { id: 'editor-screen' }, svg('circle', { cx: W / 2, cy: H / 2, r: Math.min(W, H) / 2 })));
    if (drag && drag.moved && custom.mode === 'easy') {
      const lines = [];
      gridLines(W).forEach((x, i) => { if (i % 2 === 0) lines.push(svg('line', { x1: x, y1: 0, x2: x, y2: H })); });
      gridLines(H).forEach((y, i) => { if (i % 2 === 0) lines.push(svg('line', { x1: 0, y1: y, x2: W, y2: y })); });
      kids.push(svg('g', { class: 'grid' }, lines));
    }
    const probs = custom.mode === 'free' ? problems(custom, round) : null;
    custom.items.forEach((it, i) => {
      const dragging = drag && drag.kind !== 'new' && drag.index === i && drag.moved && drag.rect;
      let cls = i === selected ? 'sel' : '';
      if (probs && (probs[i].overlap.length || probs[i].hidden)) cls += ' warn';
      if (dragging) cls += ' ghost-src';
      kids.push(itemSvg(it, i, it, cls));
    });
    if (drag && drag.kind !== 'new' && drag.moved && drag.rect) {
      const it = custom.items[drag.index];
      const cls = `dragging${drag.outside ? ' remove' : (drag.valid ? '' : ' bad')}`;
      kids.push(itemSvg(it, drag.index, drag.rect, cls));
    }
    if (drag && drag.kind === 'new' && drag.rect) {
      kids.push(itemSvg(normalizeItem({ ...drag.item, ...drag.rect }), -1, drag.rect, `dragging${drag.valid ? '' : ' bad'}`));
    }
    // The shift lights (when on) are drawn over the items, as on the screen. In screen
    // pixels; the canvas may be another size.
    const lamps = shiftLights();
    if (lamps.length) {
      kids.push(svg('g', { class: 'shift-guide', transform: `scale(${W / screen.w} ${H / screen.h})` }, lampsSvg(lamps)));
    }
    if (selected >= 0 && selected < custom.items.length && !(drag && drag.moved)) {
      kids.push(...handlesSvg(selected, custom.items[selected]));
    }
    replace(svgEl, ...kids);
    outsideNote.hidden = !(drag && drag.outside);
    // The page's background behind it all, with the items as the places to keep clear (as the
    // screen, a line needs no room of its own).
    const sx = screen.w / W;
    const sy = screen.h / H;
    const bd = backdrop(custom.items.filter((it) => !isLine(it)).map((it) => ({ x: it.x * sx, y: it.y * sy, w: it.w * sx, h: it.h * sy })));
    for (const c of [...stage.children]) if (c.classList.contains('screen-bg') && c !== bd) c.remove();
    if (bd && stage.firstChild !== bd) stage.prepend(bd);
    stage.classList.toggle('screen-stack', !!bd);
  }

  // Whether `it` is a gauge with more than one value of which none is there.
  function isEmptyGauge(it) {
    return it.type === 'value' && hasDial(it.style) && designValues(designOf(it.look)) > 1 && gaugeGeometry(it.w, it.h, it.style, normalizeLook(it.look)).valid
      && keysOf(it).map(describe).every((d) => d.off || !d.available);
  }

  // Why that is, and what to do about it.
  function whyEmpty(it) {
    const values = keysOf(it).map(describe);
    const names = (list) => list.map((d) => d.label).join(', ').replace(/, ([^,]*)$/, ' and $1');
    const off = values.filter((d) => d.off);
    const unknown = values.filter((d) => !d.off);
    const why = [];
    if (unknown.length) {
      const them = off.length ? names(unknown) : (unknown.length > 1 ? 'they' : 'it');
      why.push(`The profile in use does not say where ${them} ${unknown.length > 1 ? 'are' : 'is'} in the messages of your ECU. Choose the profile of your ECU on the Profiles tab, or upload its DBC file there.`);
    }
    if (off.length) why.push(`${names(off)} ${off.length > 1 ? 'are' : 'is'} off in the value list below: turn ${off.length > 1 ? 'them' : 'it'} on there.`);
    return h('div', { class: 'banner banner-info', style: { margin: '12px 0 0' } }, `The gauge with ${names(values)} is empty. ${why.join(' ')}`,
      unknown.length && toProfiles ? h('div', { class: 'row' }, h('button', { class: 'small', onclick: toProfiles }, 'Open Profiles')) : null);
  }

  function renderWarnings() {
    const parts = [];
    if (custom.mode === 'free') {
      const p = problems(custom, round);
      const hidden = p.filter((x) => x.hidden).length;
      if (hidden) parts.push(h('p', { class: 'small warn-text' }, `${hidden} item${hidden === 1 ? ' sticks' : 's stick'} out of the screen: ${round ? 'the corners of the round screen are not visible' : 'that part is not visible'}.`));
    }
    const empty = custom.items.filter(isEmptyGauge);
    parts.push(...empty.map(whyEmpty));
    // A map says itself what it misses.
    const values = custom.items.filter((it) => it.type !== 'map' && !empty.includes(it)).flatMap(keysOf).map(describe);
    const leftOut = (n, why) => {
      if (n) parts.push(h('p', { class: 'small muted' }, `${n} value${n === 1 ? ' is' : 's are'} ${why} (orange outline): the screen leaves ${n === 1 ? 'it' : 'them'} out.`));
    };
    leftOut(values.filter((d) => d.off).length, 'off in the value list');
    leftOut(values.filter((d) => !d.off && !d.available).length, 'not in the CAN data of this profile');
    replace(warnings, ...parts);
  }

  function renderPalette() {
    const on = new Set(custom.items.filter((it) => it.type === 'value').flatMap(keysOf));
    const left = values().filter((v) => !on.has(v.key));
    const chips = left.map((v) => [v.label, { type: 'value', key: v.key, big: false, bar: false }]);
    if (!hasStatus(custom)) chips.push(['CAN status', { type: 'status' }]);
    if (!hasClock(custom)) chips.push(['Clock', { type: 'clock', seconds: false, hour12: false }]);
    if (!hasGMeter(custom)) chips.push(['G-meter', newGMeter()]);
    const graphed = new Set(custom.items.filter((it) => it.type === 'graph').map((it) => it.key));
    const next = values().find((v) => !graphed.has(v.key) && v.key !== 'g_total') || values()[0];
    if (next) chips.push(['Graph', newGraph(next.key)]);
    if (maps) chips.push(['Correction map', maps.start()]);
    chips.push(['Text', NEW_TEXT], ['Icon', NEW_ICON]);
    if (pictures) chips.push(['Picture', { type: 'picture' }]);
    chips.push(['Horizontal line', newLine(custom, false)], ['Vertical line', newLine(custom, true)]);
    const full = ['value', ...Object.keys(NAMES)].map((type) => ({ type })).filter((item) => isFull(custom, item)).map(fullText);
    const how = left.length
      ? 'Drag a value onto the screen, or tap it to put it where there is room. Values come from the value list below.'
      : 'Every value of the value list is on this page. Add more values to the list below.';
    replace(palette,
      h('div', { class: 'chips' }, chips.map(([label, item]) => {
        const chip = h('button', {
          type: 'button', class: `chip${item.type === 'value' ? '' : ' extra'}`, disabled: isFull(custom, item),
          title: 'Drag onto the screen, or tap to add',
        }, `+ ${label}`);
        chip.addEventListener('pointerdown', (e) => startNew(e, item, chip));
        chip.addEventListener('pointermove', moveNew);
        chip.addEventListener('pointerup', (e) => endNew(e, false));
        chip.addEventListener('pointercancel', (e) => endNew(e, true));
        chip.addEventListener('keydown', (e) => {
          if (e.key !== 'Enter' && e.key !== ' ') return;
          e.preventDefault();
          place(item, null, null);
        });
        return chip;
      })),
      h('p', { class: 'small muted' }, full.length ? full.join(' ') : how));
  }

  function numberInput(label, value, onset, step = 2) {
    const input = h('input', {
      type: 'number', value: String(value), step,
      onchange: () => {
        const v = Number(input.value);
        if (Number.isFinite(v)) onset(v);
        else input.value = String(value);
      },
    });
    return field(label, input);
  }

  // Where the dashboard's time comes from, below the clock's settings.
  function clockInfo() {
    const out = h('p', { class: 'small muted' }, 'Asking the dashboard for its time…');
    if (!clockStatus) {
      out.textContent = '';
      return out;
    }
    clockStatus().then((s) => {
      const lines = [];
      if (!s.valid) {
        lines.push('The dashboard does not know the time yet. It gets it from your phone when this web page connects, or from the internet when it is connected to a network on the Network tab. Until then the clock shows --:--.');
      } else {
        const d = new Date(s.now);
        const from = { internet: 'the internet', phone: 'your phone', rtc: 'its clock chip' }[s.source] || 'unknown';
        lines.push(`The dashboard's time: ${clockText(d.getHours(), d.getMinutes(), d.getSeconds())}, from ${from}${s.zone ? `, time zone ${s.zone}` : ''}.`);
      }
      if (s.rtc && !s.rtcKept) {
        lines.push('Its clock chip had no time at the last start: a coin cell on the board\'s RTC battery header keeps the time while the power is off.');
      }
      out.textContent = lines.join(' ');
    }).catch(() => {
      out.textContent = 'The dashboard gets the time from your phone when this web page connects, or from the internet.';
    });
    return out;
  }

  // The colours and options of an item, which stay open while it is drawn again.
  const lookDetails = (content, title = 'Colours and options') => fold('look', title, content);

  // A part of the panel that can be closed, by the name `id`.
  function fold(id, title, content) {
    const details = h('details', { class: 'look-details' }, h('summary', null, title), content);
    details.open = foldsOpen.has(id);
    details.addEventListener('toggle', () => (details.open ? foldsOpen.add(id) : foldsOpen.delete(id)));
    return details;
  }

  // The design and look of gauge `it`: its own look, or the default look.
  function lookParts(it) {
    const own = !!it.look;
    const look = own ? it.look : defaultLook();
    const sample = sampleOf(it.key, it);
    const design = normalizeLook(look).design;
    const many = designValues(design) > 1;
    const setLook = (next) => editFrom(() => { it.look = next; });
    const tiles = designTiles(design, sample, (v) => {
      if (v === design) return;
      if (v === 'peak') wantPeak(it.key);
      edit(() => giveDesign(it, v));
    }, { style: it.style });
    const details = lookDetails(lookPanel(look, sample.theme || {}, { onInput: (next) => live(() => { it.look = next; }), onChange: setLook }));
    const usesDefault = !own || sameLook(it.look, defaultLook());
    // A look for more values says nothing about a gauge with one, and the other way round.
    const gauges = custom.items.filter((x) => x.type === 'value' && hasDial(x.style || 'number') && designValues(designOf(x.look)) === 1);
    return [
      h('div', { class: 'field' }, h('span', null, 'Design'), tiles,
        h('div', { class: 'small muted', style: { marginTop: '4px' } }, own
          ? `Its own look: ${DESIGNS.find((x) => x.value === design).label}${usesDefault ? ', the same as the default look' : ''}.`
          : `The default look (${DESIGNS.find((x) => x.value === design).label}), which every gauge without a look of its own has, on every page. A change below gives this gauge its own look; "Make this the default look" then makes it the default.`)),
      design === 'limit' && limitNote(it.key) ? h('p', { class: 'small warn-text' }, limitNote(it.key)) : null,
      ...limitParts(it, design, sample),
      many ? valueParts(it, design) : null,
      details,
      h('div', { class: 'row wrap-row' },
        h('button', { class: 'small', onclick: () => setLook({ design }) }, 'Reset to design defaults'),
        own ? h('button', { class: 'small', onclick: () => edit(() => { delete it.look; delete it.parts; }) }, 'Use the default look') : null,
        gauges.length > 1 && !many ? h('button', {
          class: 'small',
          onclick: () => edit(() => {
            for (const x of gauges) {
              if (own) x.look = JSON.parse(JSON.stringify(it.look));
              else delete x.look;
            }
            toast(`All ${gauges.length} gauges on this page have this look now.`, 'ok');
          }),
        }, 'Use this look for all gauges on this page') : null,
        own && !usesDefault && !many ? h('button', {
          class: 'small',
          onclick: () => edit(() => {
            setDefaultLook(JSON.parse(JSON.stringify(it.look)));
            // Gauges with this very look now follow the default look.
            for (const p of custom.items) if (p.look && sameLook(p.look, it.look) && p !== it) delete p.look;
            delete it.look;
            toast('This is the default look now: every gauge without its own look uses it, also on the other pages.', 'ok', 5000);
          }, looks.get()),
        }, 'Make this the default look') : null),
    ];
  }

  // A number in the value's unit that may be left empty: then it is `auto` (a fraction of the scale).
  function optionalNumber(it, k, label, sample, auto) {
    const unit = unitOf(it.key);
    const text = unit ? unit.text : describe(it.key).unit;
    const { min, max } = sample.scale;
    const own = Number.isFinite(it[k]) ? String(shownNumber(unit, it[k])) : '';
    const input = h('input', {
      type: 'number', step: 'any', value: own, placeholder: String(Number((min + (max - min) * auto).toPrecision(3))),
      onchange: () => {
        const v = Number(input.value);
        if (input.value !== '' && !Number.isFinite(v)) input.value = own;
        else edit(() => { if (input.value === '') delete it[k]; else it[k] = ownNumber(unit, v); });
      },
    });
    return field(text ? `${label} (${text})` : label, input);
  }

  // Where the zones or the middle of a design lie on the scale.
  function limitParts(it, design, sample) {
    const auto = placesOnScale(sample.zones || []);
    if (design === 'zones') {
      return [h('div', { class: 'grid2' },
        optionalNumber(it, 'zoneLow', 'Low zone ends at', sample, auto.low), optionalNumber(it, 'zoneHigh', 'High zone starts at', sample, auto.high)),
      h('p', { class: 'small muted' }, 'Left empty, the zones follow the limits of this value\'s alerts. Their colours are under "Colours and options".')];
    }
    if (design === 'middle') {
      return [optionalNumber(it, 'middle', 'Middle: the arc starts here', sample, sample.autoMiddle ?? auto.middle),
        h('p', { class: 'small muted' }, 'Left empty: 14.7 for the AFR, 1 for lambda, and halfway the scale for other values.')];
    }
    return [];
  }

  // The values of a design with more than one: per place which value, its colour, and what this gauge
  // calls it and has as its scale.
  function valueParts(it, design) {
    const offered = values();
    const parts = filledParts(it);
    // Changes part `i`; undefined takes a field away.
    const set = (i, change) => {
      const next = Array.from({ length: Math.max(i + 1, it.parts?.length || 0) }, (_, k) => ({ ...it.parts?.[k] }));
      Object.assign(next[i], change);
      it.parts = normalizeParts(next, it.look);
    };
    return h('div', { class: 'stack gauge-values' }, h('h4', null, 'Values'), parts.map((part, i) => {
      const [name] = DESIGN_PARTS[design][i];
      const color = h('input', {
        type: 'color', value: part.color.toLowerCase(), 'aria-label': `${name}: colour`,
        oninput: () => live(() => set(i, { color: color.value.toUpperCase() })),
        onchange: () => edit(() => set(i, { color: color.value.toUpperCase() })),
      });
      const known = offered.some((o) => o.key === part.key);
      const sel = h('select', {
        'aria-label': `${name}: value`,
        onchange: () => edit(() => {
          // Another value: what was set for the one before it does not fit.
          set(i, { label: undefined, gaugeMin: undefined, gaugeMax: undefined, ...(i > 0 ? { key: sel.value } : {}) });
          if (i === 0) it.key = sel.value;
        }),
      }, i > 0 ? h('option', { value: '', selected: !part.key }, '(nothing)') : null,
      offered.map((o) => h('option', { value: o.key, selected: o.key === part.key }, o.label)),
      part.key && !known ? h('option', { value: part.key, selected: true }, unofferedLabel(describe(part.key))) : null);
      return h('div', { class: 'gauge-value' },
        h('div', { class: 'row' }, color, h('label', { class: 'field grow' }, h('span', null, name), sel)),
        part.key ? partDetails(part, i, name, set) : null);
    }));
  }

  // The label and the scale of one of the values of a gauge; empty: those of the value list.
  function partDetails(part, i, name, set) {
    const d = describe(part.key);
    const unit = unitOf(part.key);
    const text = unit ? unit.text : d.unit;
    const auto = scaleOf(part.key);
    const label = h('input', {
      type: 'text', maxLength: 24, value: part.label || '', placeholder: d.label, 'aria-label': `${name}: label`,
      onchange: () => edit(() => set(i, { label: label.value.trim() || undefined })),
    });
    const end = (k, title, by) => {
      const own = Number.isFinite(part[k]) ? String(shownNumber(unit, part[k])) : '';
      const input = h('input', {
        type: 'number', step: 'any', value: own, placeholder: String(by), 'aria-label': `${name}: ${title}`,
        onchange: () => {
          const v = Number(input.value);
          if (input.value !== '' && !Number.isFinite(v)) input.value = own;
          else edit(() => set(i, { [k]: input.value === '' ? undefined : ownNumber(unit, v) }));
        },
      });
      return field(text ? `${title} (${text})` : title, input);
    };
    const out = h('details', null, h('summary', { class: 'small' }, 'Label and scale'),
      field('Label', label), h('div', { class: 'grid2' }, end('gaugeMin', 'Scale from', auto.min), end('gaugeMax', 'Scale to', auto.max)));
    out.open = partsOpen.has(i);
    out.addEventListener('toggle', () => (out.open ? partsOpen.add(i) : partsOpen.delete(i)));
    return out;
  }

  // The ends of the bar of `it`: the scale of its value.
  function barOfValue(it) {
    const unit = unitOf(it.key);
    const { min, max } = scaleOf(it.key);
    [it.barMin, it.barMax] = [ownNumber(unit, min), ownNumber(unit, max)];
  }

  // To choose the value of an item with; `more()`: what else changes with it.
  function valueSelect(it, more = () => {}) {
    const opts = values();
    const sel = h('select', {
      'aria-label': 'Value',
      onchange: () => edit(() => {
        it.key = sel.value;
        for (const k of ['zoneLow', 'zoneHigh', 'middle']) delete it[k];  // those of another value
        if (it.bar) barOfValue(it);
        more();
      }),
    }, opts.map((o) => h('option', { value: o.key, selected: o.key === it.key }, o.label)),
    opts.some((o) => o.key === it.key) ? null : h('option', { value: it.key, selected: true }, unofferedLabel(describe(it.key))));
    return sel;
  }

  // Another plate for graph or map `it`: in easy mode a rectangle has corners that a round one has not.
  function setWide(it, wide) {
    edit(() => {
      it.wide = wide;
      const { x, y, w, h: height } = it;
      const i = custom.items.indexOf(it);
      if (custom.mode === 'free' || fitsEasy(custom, i, { x, y, w, h: height }, round)) return;
      const rest = { ...custom, items: custom.items.filter((other) => other !== it) };
      const spot = freeSpot(rest, defaultRect(custom, it), round, it, { x: x + w / 2, y: y + height / 2 });
      if (spot) Object.assign(it, spot);
    });
  }

  // The colour and the thickness of a line.
  function lineParts(it) {
    const color = h('input', {
      type: 'color', value: it.color.toLowerCase(), 'aria-label': 'Colour of the line',
      oninput: () => live(() => { it.color = color.value.toUpperCase(); }),
      onchange: () => edit(() => { it.color = color.value.toUpperCase(); }),
    });
    const text = () => `Thickness: ${thicknessOf(it)} pixels`;
    const label = h('span', null, text());
    const setThickness = () => Object.assign(it, withThickness(it, Number(slider.value), custom));
    const slider = h('input', {
      type: 'range', ...LINE_THICKNESS, step: 2, value: String(thicknessOf(it)), 'aria-label': 'Thickness of the line',
      oninput: () => {
        live(setThickness);
        label.textContent = text();
      },
      onchange: () => {
        const focused = document.activeElement === slider;
        edit(setThickness);
        if (focused) focusOn(panel.querySelector('input[type="range"]'));  // it was drawn again
      },
    });
    return [
      h('label', { class: 'row look-color' }, color, h('span', { class: 'grow' }, 'Colour')),
      h('label', { class: 'field' }, label, slider),
    ];
  }

  function renderPanel() {
    if (selected < 0 || selected >= custom.items.length) {
      replace(panel, custom.items.length ? h('p', { class: 'small muted' }, 'Tap an item on the screen to change it.') : null);
      return;
    }
    const it = custom.items[selected];
    const parts = [h('h3', null, titleOf(it))];
    if (isLine(it)) parts.push(...lineParts(it));
    if (it.type === 'gmeter') {
      parts.push(...gMeterParts(it, { edit, editFrom, live, theme: theme(), details: (content) => lookDetails(content, 'Colours'), note: motionNote() }));
    }
    if (it.type === 'clock') {
      parts.push(switchRow('Seconds', it.seconds, (on) => edit(() => { it.seconds = on; }), 'Shows 14:05:09 instead of 14:05.'));
      parts.push(switchRow('12-hour clock', it.hour12, (on) => edit(() => { it.hour12 = on; }), 'Shows 2:05 PM instead of 14:05.'));
      parts.push(clockInfo());
    }
    if (isArt(it)) parts.push(...artParts(it, { edit, editFrom, live, pictures, again: pictureCame }));
    if (it.type === 'graph') {
      const unit = unitOf(it.key);
      const scale = gauge(it.key)?.scale || { min: 0, max: 100 };
      parts.push(...graphParts(it, {
        edit, editFrom, live, theme: theme(), details: (content) => lookDetails(content, 'Colours and thickness'),
        value: field('Value', valueSelect(it, () => {
          for (const k of ['min', 'max', 'helpAt', 'helpKey']) delete it[k];  // those of another value
        })),
        unit: {
          text: unit?.text || describe(it.key).unit, shown: (v) => shownNumber(unit, v), own: (v) => ownNumber(unit, v),
          middle: ownNumber(unit, Number(((scale.min + scale.max) / 2).toPrecision(3))),
        },
        others: helpValues(it.key), setWide: (on) => setWide(it, on),
      }));
    }
    if (it.type === 'map') {
      const then = (how) => (fn) => how(() => { fn(); maps?.changed(it); });
      parts.push(...mapParts(it, {
        edit: then(edit), editFrom, live, theme: theme(), fold, choices: (now) => maps?.choices(now) || [],
        unitOf: (key) => {
          const unit = unitOf(key);
          return { text: unit?.text || (key ? describe(key).unit : ''), shown: (v) => shownNumber(unit, v), own: (v) => ownNumber(unit, v) };
        },
        ownUnit: (key) => maps?.ownUnit(key) || '', notes: maps?.notes(it) || [], setWide: (on) => setWide(it, on), whole: () => maps?.whole(),
      }));
    }
    if (it.type === 'value') {
      const sel = valueSelect(it);
      const style = it.style || 'number';
      const many = hasDial(style) && designValues(designOf(it.look)) > 1;  // it has a list of its own
      if (!many) parts.push(field('Value', sel));
      parts.push(h('div', { class: 'field' }, h('span', null, 'Show as'),
        segmented(many ? STYLES.filter((s) => s.value !== 'gauge') : STYLES, style, (v) => edit(() => { if (v === 'number') delete it.style; else it.style = v; })),
        hasDial(style) ? h('div', { class: 'small muted', style: { marginTop: '4px' } },
          `A gauge${style === 'both' ? ' with the number in it' : ''}. Its scale is set per value in the value list below; alert limits colour it. Too small for a dial, the screen shows the number.`) : null));
      if (hasDial(style)) parts.push(...lookParts(it));
      if (style !== 'gauge') {
        parts.push(switchRow('Big number', it.big, (on) => edit(() => { it.big = on; }), 'Larger digits, never slowed down by the refresh speed.'));
      }
      if (style === 'number') {
        parts.push(h('div', { class: 'field' }, h('span', null, 'Label'),
          segmented(LABEL_ALIGNS, normalizeAlign(it.labelAlign), (align) => edit(() => { if (align === 'center') delete it.labelAlign; else it.labelAlign = align; }), { label: 'Place of the label' })));
        parts.push(switchRow('Bar', it.bar, (on) => edit(() => {
          it.bar = on;
          if (on && (it.barMin ?? 0) === 0 && (it.barMax ?? 7500) === 7500 && it.key !== 'rpm') barOfValue(it);  // nobody chose those
        }), 'A bar along the bottom that fills from start to end.'));
      }
      if (it.bar && style === 'number') {
        const unit = unitOf(it.key);
        const end = (label, k) => numberInput(unit ? `${label} (${unit.text})` : label, shownNumber(unit, it[k]),
          (v) => edit(() => { it[k] = ownNumber(unit, v); }), 'any');
        parts.push(h('div', { class: 'grid2' }, end('Bar start', 'barMin'), end('Bar end', 'barMax')));
      }
    }
    if (custom.mode === 'free') {
      const set = (k) => (v) => edit(() => { Object.assign(it, clampFree({ ...it, [k]: v }, custom, it)); });
      const length = isVertical(it) ? 'h' : 'w';
      parts.push(h('div', { class: 'grid2' },
        numberInput('X', it.x, set('x')), numberInput('Y', it.y, set('y')),
        isLine(it) ? numberInput('Length', it[length], set(length))
          : [numberInput('Width', it.w, set('w')), numberInput('Height', it.h, set('h'))]));
      parts.push(h('div', { class: 'row' },
        h('button', { class: 'small', disabled: selected >= custom.items.length - 1, onclick: () => edit(() => { selected = raise(custom, selected); }) }, 'Forward'),
        h('button', { class: 'small', disabled: selected <= 0, onclick: () => edit(() => { selected = lower(custom, selected); }) }, 'Backward')));
    } else {
      const c = cell(custom);
      const min = minSize('easy', it);
      const size = isLine(it) ? `${Math.max(it.w, it.h)} pixels long; the grid is ${Math.round(c.w)} pixels.`
        : `${it.w} × ${it.h} pixels; the grid is ${Math.round(c.w)} pixels, the smallest size ${min.w} × ${min.h}.`;
      parts.push(h('p', { class: 'small muted' }, size));
    }
    parts.push(h('div', { class: 'row' }, h('button', { class: 'small danger', onclick: () => removeItem(selected) }, 'Remove')));
    replace(panel, ...parts);
  }

  return {
    el,
    // A (new) custom layout to edit; `fresh`: another page, so selection and undo start over.
    setCustom(next, fresh) {
      custom = next;
      W = custom.w > 0 ? custom.w : screen.w;
      H = custom.h > 0 ? custom.h : screen.h;
      svgEl.setAttribute('viewBox', `0 0 ${W} ${H}`);
      if (fresh) {
        selected = -1;
        undo = [];
      }
      if (selected >= custom.items.length) selected = -1;
      if (drag) return;
      renderAll();
    },
    dragging: () => !!drag,
    // Runs `fn` now, or when the drag in progress ends.
    whenIdle(fn) {
      if (drag) afterDrag = fn;
      else fn();
    },
  };
}
