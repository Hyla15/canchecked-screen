// The Display tab's "Shift lights" card: on or off, how much of the edge they take, dots or a
// solid band, and the RPM to shift at; the rest follows from that (model/shift_light.js).

import {
  RPM_DEFAULT, RPM_MAX, RPM_MIN, SHAPES, STYLES, normalizeShiftLight, shiftLamps, stepSummary, storedShiftLight,
} from '../model/shift_light.js';
import { field, h, replace, segmented, switchRow } from '../ui.js';
import { lampsSvg, screenPreview } from './screen_svg.js';

const SHAPE_HINTS = { top: 'Along the top', half: 'The upper half', ring: 'All the way round' };

export function createShiftCard({ st, changed, screenInfo }) {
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
    const input = h('input', {
      type: 'number', inputMode: 'numeric', min: RPM_MIN, max: RPM_MAX, step: 50, value: String(cur.rpm),
      'aria-label': 'Shift at (RPM)',
      onchange: () => {
        let v = Math.round(Number(input.value));
        if (!Number.isFinite(v) || input.value === '') v = RPM_DEFAULT;
        set({ rpm: Math.max(RPM_MIN, Math.min(RPM_MAX, v)) });
      },
    });
    replace(el,
      h('summary', null, `Shift lights${cur.enabled ? `: shift at ${cur.rpm} rpm` : ''}`),
      h('div', { class: 'stack' },
        switchRow('Shift lights', cur.enabled, (on) => set({ enabled: on }),
          'Lights along the edge of the screen, on every page. They come on from the outside in as the RPM rises, and all of them flash when it is time to shift.'),
        cur.enabled ? shapeCards(cur, set) : null,
        cur.enabled ? h('div', { class: 'field' }, h('span', null, 'Look'),
          segmented(STYLES, cur.style, (style) => set({ style }), { label: 'Look of the shift lights' })) : null,
        cur.enabled ? field(`Shift at (${RPM_MIN} to ${RPM_MAX} rpm)`, input) : null,
        cur.enabled ? steps(cur) : null,
        noRpm ? h('div', { class: 'banner banner-warn' }, 'The active profile has no RPM, so the shift lights stay off.') : null,
        cur.enabled ? h('p', { class: 'small muted' }, 'A light that is off shows nothing, so the lights only cover what is under them while they are on. Try them with Demo on the Live tab.') : null));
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
