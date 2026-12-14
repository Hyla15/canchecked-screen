// Editor of a custom page (Display tab, layout "Your own"): the screen with its items.
//  - Drag an item to move it, a corner of the selected item to resize it.
//  - Drag a value (or the CAN status or the clock) from the list below onto the screen to
//    add it (or tap it), and an item off the screen to remove it.
//  - A value added is asked "Show as": the number or one of the five gauge designs (the last
//    choice is preselected; tapping beside the question gives the number).
//  - Easy mode snaps to a grid and keeps items apart and on the screen; Advanced places
//    freely and lets items overlap (later ones on top).
// It edits `custom` (a page's "custom" in the draft) in place and calls onChange().

import { ask, field, h, replace, segmented, svg, switchRow } from '../ui.js';
import { designTiles, lookPanel } from './look_editor.js';
import { DESIGNS, normalizeLook, sameLook } from '../model/gauge_design.js';
import { clockText } from '../model/clock.js';
import { dotColor } from '../model/shift_light.js';
import { STYLES, hasDial } from '../model/gauge.js';
import { gaugeSvg } from './gauge_svg.js';
import {
  MAX_ITEMS, clampFree, cell, defaultRect, fitsEasy, freeSpot, gridLines, hasClock, hasProblems, hasStatus,
  lower, minSize, moved, nearestFit, normalizeItem, problems, raise, resized, tidyForEasy,
} from '../model/custom_layout.js';

const CORNERS = ['nw', 'ne', 'sw', 'se'];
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
const UNDO_MAX = 30;

// `clockStatus()`: a promise of GET /api/time, for the clock's panel. `gauge(key, look)`: the
// scale, zones, theme and look of a value's dial. `backdrop(occupied)`: the page's background
// (an element to put behind the items; occupied: where the items are, in screen pixels).
// `defaultLook()` / `setDefaultLook(look)`: the default look (display.json "gaugeLook") of
// every gauge without a look of its own, on every page.
export function createLayoutEditor({
  screen, toast, onChange, describe, values, clockStatus, shiftLights = () => null, gauge = () => null,
  backdrop = () => null, defaultLook = () => ({ design: 'classic' }), setDefaultLook = () => {},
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
  let lookOpen = false;   // the colours and options of the selected gauge are shown
  let picking = false;    // a colour is being picked (one undo step for the whole pick)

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

  function remember() {
    undo.push(JSON.stringify(custom));
    if (undo.length > UNDO_MAX) undo.shift();
  }

  function commit() {
    onChange();
    renderAll();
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
    if (custom.items.length >= MAX_ITEMS) {
      toast(`A page holds at most ${MAX_ITEMS} items.`, 'bad');
      return;
    }
    remember();
    custom.items.push(normalizeItem({ ...item, ...rect }));
    selected = custom.items.length - 1;
    commit();
  }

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
    drag.rect = drag.kind === 'move'
      ? moved(drag.start, dx, dy, custom, custom.mode, drag.item)
      : resized(drag.start, drag.corner, dx, dy, custom, custom.mode, drag.item);
    drag.outside = drag.kind === 'move' && !p.inside;
    drag.valid = custom.mode === 'free' || fitsEasy(custom, drag.index, drag.rect, round, drag.item);
    renderSoon();
  });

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
      drag.rect = custom.mode === 'free' ? clampFree(start, custom, drag.item) : moved(start, 0, 0, custom, 'easy', drag.item);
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
        if (choice !== normalizeLook(defaultLook()).design) it.look = { design: choice };
        rect = null;  // a gauge gets a square place
      }
    }
    const at = rect || placeFor(it, near);
    if (at) addItem(it, at);
    else toast('No free room on the screen. Make items smaller, or use Advanced.', 'info', 5000);
  }

  // "Show as": the number or a gauge design. Resolves to "number" or a design id; tapping
  // beside it (or Escape) is the number.
  function chooseShow(item) {
    const last = lastChoice();
    const sample = { ...gauge(item.key, null), label: describe(item.key).label, unit: describe(item.key).unit, decimals: describe(item.key).decimals };
    return new Promise((resolve) => {
      const before = document.activeElement;
      const done = (v) => {
        overlay.remove();
        document.removeEventListener('keydown', onKey);
        if (before && before.isConnected) before.focus();
        rememberChoice(v);
        resolve(v);
      };
      const onKey = (e) => { if (e.key === 'Escape') done('number'); };
      const tiles = designTiles(last, sample, done, { number: true });
      const overlay = h('div', { class: 'overlay', onclick: (e) => { if (e.target === overlay) done('number'); } },
        h('div', { class: 'dialog', role: 'dialog', 'aria-modal': 'true', 'aria-label': `Show ${sample.label} as` },
          h('h2', null, `Show ${sample.label} as`),
          tiles,
          h('p', { class: 'small muted' }, 'A number, or a gauge in one of five designs. You can change it later under "Show as", and its colours under "Colours and options".')));
      document.addEventListener('keydown', onKey);
      document.body.append(overlay);
      const on = tiles.querySelector('.on') || tiles.firstChild;
      on.focus();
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
          Object.assign(custom, JSON.parse(prev));
          selected = Math.min(selected, custom.items.length - 1);
          commit();
        },
      }, 'Undo'));
    help.textContent = custom.mode === 'free'
      ? 'Place and size freely. Items may overlap: the later one is drawn on top and its background is see-through. Forward and Backward change the order.'
      : 'Drag to move, drag a corner of the selected item to resize. Everything snaps to a grid, nothing overlaps and all stays on the screen. Drag an item off the screen to remove it.';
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
    } else {
      const d = describe(it.key);
      const look = hasDial(it.style) ? gauge(it.key, it.look) : null;
      const dial = look ? gaugeSvg(r, { style: it.style, ...look, label: d.label, unit: d.unit, decimals: d.decimals }) : null;
      kids.push(svg('rect', { class: `slot${big ? ' big' : ''}${d.available ? '' : ' missing'}${dial ? ' dial' : ''} ${cls}`, x: r.x + 1, y: r.y + 1, width: Math.max(0, r.w - 2), height: Math.max(0, r.h - 2) }));
      if (dial) return svg('g', { 'data-item': i, class: 'item' }, kids, dial);
      const size = textSize(r, big);
      const barH = it.bar ? Math.max(6, r.h * 0.1) : 0;
      const cy = r.y + (r.h - barH) / 2;
      kids.push(svg('text', { x: r.x + r.w / 2, y: cy - (d.unit ? size * 0.35 : 0), style: `font-size:${size}px` }, d.label));
      if (d.unit) kids.push(svg('text', { class: 'unit', x: r.x + r.w / 2, y: cy + size * 0.75, style: `font-size:${size * 0.75}px` }, d.unit));
      if (barH) kids.push(svg('rect', { class: 'bar', x: r.x + r.w * 0.06, y: r.y + r.h - barH - 2, width: r.w * 0.88, height: barH }));
    }
    return svg('g', { 'data-item': i, class: 'item' }, kids);
  }

  function handlesSvg(i, r) {
    const size = Math.max(14, Math.min(W, H) * 0.035);
    const pos = { nw: [r.x, r.y], ne: [r.x + r.w, r.y], sw: [r.x, r.y + r.h], se: [r.x + r.w, r.y + r.h] };
    return CORNERS.map((c) => svg('g', { 'data-corner': c, 'data-item': i, class: 'handle' },
      svg('circle', { class: 'hit', cx: pos[c][0], cy: pos[c][1], r: size * 2 }),
      svg('circle', { cx: pos[c][0], cy: pos[c][1], r: size * 0.7 })));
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
    kids.push(round
      ? svg('circle', { class: 'screen', cx: W / 2, cy: H / 2, r: Math.min(W, H) / 2 - 2 })
      : svg('rect', { class: 'screen', x: 2, y: 2, width: W - 4, height: H - 4, rx: 12 }));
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
    const dots = shiftLights();
    if (dots && dots.length) {
      const sx = W / screen.w;
      const sy = H / screen.h;
      kids.push(svg('g', { class: 'shift-guide' }, dots.map((d, i) => svg('circle', {
        class: 'shift-dot', cx: d.x * sx, cy: d.y * sy, r: d.r * Math.min(sx, sy), fill: dotColor(i),
      }))));
    }
    if (selected >= 0 && selected < custom.items.length && !(drag && drag.moved)) {
      kids.push(...handlesSvg(selected, custom.items[selected]));
    }
    replace(svgEl, ...kids);
    outsideNote.hidden = !(drag && drag.outside);
    // The page's background behind it all, with the items as the places to keep clear.
    const sx = screen.w / W;
    const sy = screen.h / H;
    const bd = backdrop(custom.items.map((it) => ({ x: it.x * sx, y: it.y * sy, w: it.w * sx, h: it.h * sy })));
    for (const c of [...stage.children]) if (c.classList.contains('screen-bg') && c !== bd) c.remove();
    if (bd && stage.firstChild !== bd) stage.prepend(bd);
    stage.classList.toggle('screen-stack', !!bd);
  }

  function renderWarnings() {
    const parts = [];
    if (custom.mode === 'free') {
      const p = problems(custom, round);
      const hidden = p.filter((x) => x.hidden).length;
      if (hidden) parts.push(h('p', { class: 'small warn-text' }, `${hidden} item${hidden === 1 ? ' sticks' : 's stick'} out of the screen: ${round ? 'the corners of the round screen are not visible' : 'that part is not visible'}.`));
    }
    const missing = custom.items.filter((it) => it.type === 'value' && !describe(it.key).available).length;
    if (missing) parts.push(h('p', { class: 'small muted' }, `${missing} value${missing === 1 ? ' is' : 's are'} not in the CAN data of this profile (orange outline): the screen leaves ${missing === 1 ? 'it' : 'them'} out.`));
    replace(warnings, ...parts);
  }

  function renderPalette() {
    const on = new Set(custom.items.filter((it) => it.type === 'value').map((it) => it.key));
    const items = values().filter((v) => !on.has(v.key)).map((v) => ({ type: 'value', key: v.key, label: v.label }));
    if (!hasStatus(custom)) items.push({ type: 'status', label: 'CAN status' });
    if (!hasClock(custom)) items.push({ type: 'clock', label: 'Clock' });
    const full = custom.items.length >= MAX_ITEMS;
    if (!items.length) {
      replace(palette, h('p', { class: 'small muted' }, 'Every value of the value list is on this page. Add more values to the list below.'));
      return;
    }
    replace(palette,
      h('div', { class: 'chips' }, items.map((it) => {
        const chip = h('button', {
          type: 'button', class: `chip${it.type === 'value' ? '' : ' extra'}`, disabled: full,
          title: 'Drag onto the screen, or tap to add',
        }, `+ ${it.label}`);
        const item = it.type === 'status' ? { type: 'status' }
          : it.type === 'clock' ? { type: 'clock', seconds: false, hour12: false }
            : { type: 'value', key: it.key, big: false, bar: false };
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
      h('p', { class: 'small muted' }, full
        ? `A page holds at most ${MAX_ITEMS} items.`
        : 'Drag a value onto the screen, or tap it to put it where there is room. Values come from the value list below.'));
  }

  function numberInput(label, value, onset, step = 2) {
    const input = h('input', {
      type: 'number', inputMode: 'numeric', value: String(value), step,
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

  // The design and look of gauge `it`: its own look, or the default look.
  function lookParts(it, edit) {
    const own = !!it.look;
    const look = own ? it.look : defaultLook();
    const d = describe(it.key);
    const sample = { ...gauge(it.key, null), label: d.label, unit: d.unit, decimals: d.decimals };
    const design = normalizeLook(look).design;
    const setLook = (next) => edit(() => {
      it.look = next;
      picking = false;
    });
    const live = (next) => {
      if (!picking) remember();
      picking = true;
      it.look = next;
      onChange();
      renderSvg();
    };
    const tiles = designTiles(design, sample, (v) => {
      if (v === design) return;
      setLook({ design: v });
    }, { style: it.style });
    const details = h('details', { class: 'look-details' },
      h('summary', null, 'Colours and options'),
      lookPanel(look, sample.theme || {}, { onInput: live, onChange: setLook }));
    details.open = lookOpen;
    details.addEventListener('toggle', () => { lookOpen = details.open; });
    const usesDefault = !own || sameLook(it.look, defaultLook());
    const gauges = custom.items.filter((x) => x.type === 'value' && hasDial(x.style || 'number'));
    return [
      h('div', { class: 'field' }, h('span', null, 'Design'), tiles,
        h('div', { class: 'small muted', style: { marginTop: '4px' } }, own
          ? `Its own look: ${DESIGNS.find((x) => x.value === design).label}${usesDefault ? ', the same as the default look' : ''}.`
          : `The default look (${DESIGNS.find((x) => x.value === design).label}), which every gauge without a look of its own has, on every page. A change below gives this gauge its own look; "Make this the default look" then makes it the default.`)),
      details,
      h('div', { class: 'row wrap-row' },
        h('button', { class: 'small', onclick: () => setLook({ design }) }, 'Reset to design defaults'),
        own ? h('button', { class: 'small', onclick: () => edit(() => { delete it.look; }) }, 'Use the default look') : null,
        gauges.length > 1 ? h('button', {
          class: 'small',
          onclick: () => edit(() => {
            for (const x of gauges) {
              if (own) x.look = JSON.parse(JSON.stringify(it.look));
              else delete x.look;
            }
            toast(`All ${gauges.length} gauges on this page have this look now.`, 'ok');
          }),
        }, 'Use this look for all gauges on this page') : null,
        own && !usesDefault ? h('button', {
          class: 'small',
          onclick: () => edit(() => {
            setDefaultLook(JSON.parse(JSON.stringify(it.look)));
            // Gauges with this very look now follow the default look.
            for (const p of custom.items) if (p.look && sameLook(p.look, it.look) && p !== it) delete p.look;
            delete it.look;
            toast('This is the default look now: every gauge without its own look uses it, also on the other pages.', 'ok', 5000);
          }),
        }, 'Make this the default look') : null),
    ];
  }

  function renderPanel() {
    if (selected < 0 || selected >= custom.items.length) {
      replace(panel, custom.items.length ? h('p', { class: 'small muted' }, 'Tap an item on the screen to change it.') : null);
      return;
    }
    const it = custom.items[selected];
    const edit = (fn) => { remember(); fn(); commit(); };
    const title = it.type === 'status' ? 'CAN status line' : (it.type === 'clock' ? 'Clock' : describe(it.key).label);
    const parts = [h('h3', null, title)];
    if (it.type === 'clock') {
      parts.push(switchRow('Seconds', it.seconds, (on) => edit(() => { it.seconds = on; }), 'Shows 14:05:09 instead of 14:05.'));
      parts.push(switchRow('12-hour clock', it.hour12, (on) => edit(() => { it.hour12 = on; }), 'Shows 2:05 PM instead of 14:05.'));
      parts.push(clockInfo());
    }
    if (it.type === 'value') {
      const opts = values();
      const sel = h('select', {
        'aria-label': 'Value',
        onchange: () => edit(() => { it.key = sel.value; }),
      }, opts.map((o) => h('option', { value: o.key, selected: o.key === it.key }, o.label)),
      opts.some((o) => o.key === it.key) ? null : h('option', { value: it.key, selected: true }, `${describe(it.key).label} (off in the value list)`));
      parts.push(field('Value', sel));
      const style = it.style || 'number';
      parts.push(h('div', { class: 'field' }, h('span', null, 'Show as'),
        segmented(STYLES, style, (v) => edit(() => { if (v === 'number') delete it.style; else it.style = v; })),
        hasDial(style) ? h('div', { class: 'small muted', style: { marginTop: '4px' } },
          `A gauge${style === 'both' ? ' with the number in it' : ''}. Its scale is set per value in the value list below; alert limits colour it. Too small for a dial, the screen shows the number.`) : null));
      if (hasDial(style)) parts.push(...lookParts(it, edit));
      if (style !== 'gauge') {
        parts.push(switchRow('Big number', it.big, (on) => edit(() => { it.big = on; }), 'Larger digits, never slowed down by the refresh speed.'));
      }
      if (style === 'number') {
        parts.push(switchRow('Bar', it.bar, (on) => edit(() => { it.bar = on; }), 'A bar along the bottom that fills from start to end.'));
      }
      if (it.bar && style === 'number') {
        parts.push(h('div', { class: 'grid2' },
          numberInput('Bar start', it.barMin, (v) => edit(() => { it.barMin = v; }), 'any'),
          numberInput('Bar end', it.barMax, (v) => edit(() => { it.barMax = v; }), 'any')));
      }
    }
    if (custom.mode === 'free') {
      const set = (k) => (v) => edit(() => { Object.assign(it, clampFree({ ...it, [k]: v }, custom, it)); });
      parts.push(h('div', { class: 'grid2' },
        numberInput('X', it.x, set('x')), numberInput('Y', it.y, set('y')),
        numberInput('Width', it.w, set('w')), numberInput('Height', it.h, set('h'))));
      parts.push(h('div', { class: 'row' },
        h('button', { class: 'small', disabled: selected >= custom.items.length - 1, onclick: () => edit(() => { selected = raise(custom, selected); }) }, 'Forward'),
        h('button', { class: 'small', disabled: selected <= 0, onclick: () => edit(() => { selected = lower(custom, selected); }) }, 'Backward')));
    } else {
      const c = cell(custom);
      const min = minSize('easy', it);
      parts.push(h('p', { class: 'small muted' }, `${it.w} × ${it.h} pixels; the grid is ${Math.round(c.w)} pixels, the smallest size ${min.w} × ${min.h}.`));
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
