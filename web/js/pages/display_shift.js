// The Display tab's "Shift lights" card: on or off, how much of the edge they take, dots or a
// solid band, and the RPM to shift at; the rest follows from that (model/shift_light.js). And what they do
// while the engine is cold (model/cold_engine.js), with a switch of its own.

import { COLD_MARGIN, coldShiftLight, normalizeColdEngine, storedColdEngine, temperatureChoices } from '../model/cold_engine.js';
import { valueDisplay } from '../model/screen.js';
import { shownUnit } from '../model/shown_unit.js';
import { ownNumber, shownNumber } from '../profile/units.js';
import {
  RPM_DEFAULT, RPM_MAX, RPM_MIN, SHAPES, STYLES, normalizeShiftLight, shiftLamps, stepSummary, storedShiftLight,
} from '../model/shift_light.js';
import { field, h, replace, segmented, switchRow } from '../ui.js';
import { lampsSvg, screenPreview } from './screen_svg.js';

const SHAPE_HINTS = { top: 'Along the top', half: 'The upper half', ring: 'All the way round' };

export function createShiftCard({ st, changed, toast, screenInfo }) {
  const el = h('details', { class: 'card' });

  function render() {
    const d = st.draft;
    const cur = normalizeShiftLight(d.shiftLight);
    const set = (next) => {
      d.shiftLight = storedShiftLight({ ...cur, ...next });
      changed({ pages: false, editor: true, shift: true });
    };
    const rpmChannel = (st.cat?.channels || []).find((c) => c.id === 'rpm');
    const noRpm = cur.enabled && rpmChannel && !rpmChannel.mapped;
    const cold = normalizeColdEngine(d.coldEngine);
    const says = [cur.enabled ? `shift at ${cur.rpm} rpm` : '', cold.enabled ? `cold at ${coldShiftLight(cur, cold).rpm} rpm` : ''].filter(Boolean);
    replace(el,
      h('summary', null, `Shift lights${says.length ? `: ${says.join(', ')}` : ''}`),
      h('div', { class: 'stack' },
        switchRow('Shift lights', cur.enabled, (on) => set({ enabled: on }),
          'Lights along the edge of the screen, on every page. They come on from the outside in as the RPM rises, and all of them flash when it is time to shift.'),
        cur.enabled ? shapeCards(cur, set) : null,
        cur.enabled ? h('div', { class: 'field' }, h('span', null, 'Look'),
          segmented(STYLES, cur.style, (style) => set({ style }), { label: 'Look of the shift lights' })) : null,
        cur.enabled ? field(`Shift at (${RPM_MIN} to ${RPM_MAX} rpm)`, rpmInput(cur.rpm, 'Shift at (RPM)', (rpm) => set({ rpm }))) : null,
        cur.enabled ? steps(cur) : null,
        noRpm ? h('div', { class: 'banner banner-warn' }, 'The active profile has no RPM, so the shift lights stay off.') : null,
        cur.enabled ? h('p', { class: 'small muted' }, 'A light that is off shows nothing, so the lights only cover what is under them while they are on. Try them with Demo on the Live tab.') : null,
        h('div', { class: 'stack', 'data-keep': 'cold-engine' }, coldParts(cur, cold, rpmChannel && !rpmChannel.mapped))));
  }

  function rpmInput(rpm, label, onpick, otherwise = RPM_DEFAULT) {
    const input = h('input', {
      type: 'number', inputMode: 'numeric', min: RPM_MIN, max: RPM_MAX, step: 50, value: String(rpm), 'aria-label': label,
      onchange: () => {
        let v = Math.round(Number(input.value));
        if (!Number.isFinite(v) || input.value === '') v = otherwise;
        onpick(Math.max(RPM_MIN, Math.min(RPM_MAX, v)));
      },
    });
    return input;
  }

  // What they do while the engine is cold.
  function coldParts(cur, cold, noRpm) {
    const d = st.draft;
    const set = (next) => {
      const stored = storedColdEngine({ ...cold, ...next });
      if (stored) d.coldEngine = stored;
      else delete d.coldEngine;
      changed({ pages: false, editor: true, shift: true });
    };
    const lost = !cold.key;  // the difference that it looked at was removed
    const parts = [
      h('h3', null, 'Cold engine'),
      switchRow('Lower RPM while the engine is cold', cold.enabled, (on) => {
        if (on && lost) {
          toast('Choose the value that says how warm the engine is first.', 'info', 5000);
          render();
          return;
        }
        set({ enabled: on });
      }, 'Until the engine is warm the lights come on at a lower RPM, all in one colour. After that they work as set above, or stay off when they are off.'),
      h('div', { class: 'banner banner-info small', style: { margin: '12px 0 0' } },
        'This is only a picture on the screen. The dashboard sends nothing to the ECU and never changes its rev limiter: the engine can still rev higher, so it is up to you to shift.'),
    ];
    if (lost) parts.push(h('div', { class: 'banner banner-warn', style: { margin: '12px 0 0' } }, 'The value it looked at was removed, so this is off. Choose another one to turn it on again.'));
    if (!cold.enabled && !lost) return parts;

    const choices = temperatureChoices(d, st.cat);
    const known = choices.find((c) => c.key === cold.key);
    const label = cold.key ? valueDisplay(cold.key, d, st.cat).label : '';
    const sel = h('select', {
      onchange: () => { if (sel.value) set({ key: sel.value, enabled: true }); },
    }, lost ? h('option', { value: '', selected: true }, 'Choose a value…') : null,
    cold.key && !known ? h('option', { value: cold.key, selected: true }, `${label} (not in this profile)`) : null,
    choices.map((c) => h('option', { value: c.key, selected: c.key === cold.key }, c.available ? valueDisplay(c.key, d, st.cat).label : `${valueDisplay(c.key, d, st.cat).label} (not in this profile)`)));
    parts.push(field('How warm the engine is', sel));
    if (lost) return parts;

    const unit = shownUnit(cold.key, d);
    const text = valueDisplay(cold.key, d, st.cat).unit;
    const shown = String(Number(shownNumber(unit, cold.below).toFixed(1)));
    const margin = Number((COLD_MARGIN / (unit?.scale ?? 1)).toFixed(1));
    const below = h('input', {
      type: 'number', inputMode: 'decimal', step: 'any', value: shown, 'aria-label': 'Cold below',
      onchange: () => {
        const v = below.value === '' ? NaN : ownNumber(unit, Number(below.value));
        if (Number.isFinite(v) && Math.abs(v) <= 1000) set({ below: Number(v.toFixed(2)) });
        else below.value = shown;
      },
    });
    const color = h('input', {
      type: 'color', value: cold.color.toLowerCase(), 'aria-label': 'Colour while the engine is cold',
      onchange: () => set({ color: color.value.toUpperCase() }),
    });
    const sc = screenInfo();
    parts.push(
      h('div', { class: 'grid2' },
        field(`Cold below${text ? ` (${text})` : ''}`, below),
        field('Shift at while cold (rpm)', rpmInput(cold.rpm, 'Shift at while cold (RPM)', (rpm) => set({ rpm }), 4000))),
      h('label', { class: 'row' }, color, h('span', null, 'Colour of the lights while cold')),
      h('div', { class: 'page-preview', style: { maxWidth: '180px' } }, screenPreview(sc, lampsSvg(shiftLamps(cur, sc).map((l) => ({ ...l, color: cold.color }))), 'The shift lights while the engine is cold')),
      cur.enabled && cold.rpm >= cur.rpm ? h('div', { class: 'banner banner-warn', style: { margin: 0 } },
        `That is not lower than the ${cur.rpm} rpm above. The lights never come later while the engine is cold, so ${cur.rpm} rpm counts then too.`) : null,
      noRpm ? h('div', { class: 'banner banner-warn', style: { margin: 0 } }, 'The active profile has no RPM, so the lights stay off.') : null,
      known?.available ? null : h('div', { class: 'banner banner-warn', style: { margin: 0 } },
        `The active profile has no ${label}, so the lights work as usual.`),
      h('p', { class: 'small muted' }, `Without a temperature the lights work as usual: when ${label} does not come in, the dashboard cannot tell that the engine is cold. Once warm, it counts as cold again only ${margin}${text ? ` ${text}` : ''} under the limit, so the lights do not switch to and fro. The gauge "Limit mark" shows the lower RPM on its scale.`));
    return parts;
  }

  // How much of the edge they take: a picture of the screen for each, in the look chosen now.
  function shapeCards(cur, set) {
    const sc = screenInfo();
    return h('div', { class: 'layouts three', role: 'group', 'aria-label': 'Where the shift lights go' }, SHAPES.map((shape) => {
      const on = shape.value === cur.shape;
      return h('button', {
        type: 'button', class: `layout-card${on ? ' on' : ''}`, 'aria-pressed': String(on),
        onclick: () => { if (!on) set({ shape: shape.value }); },
      }, screenPreview(sc, lampsSvg(shiftLamps({ ...cur, shape: shape.value }, sc))),
      h('div', { class: 'name' }, shape.label), h('div', { class: 'desc' }, SHAPE_HINTS[shape.value]));
    }));
  }

  // The RPM where each colour comes on.
  function steps(cur) {
    const names = { green: 'Green', orange: 'Orange', red: 'Red', flash: 'All flash' };
    const all = stepSummary(cur);
    return h('div', { class: 'small' }, all.map((s, i) => h('span', { class: `shift-step ${s.color}` },
      `${names[s.color]} ${s.color === 'flash' ? 'at' : 'from'} ${s.from}${i < all.length - 1 ? ' · ' : ' rpm'}`)));
  }

  return { el, render };
}
