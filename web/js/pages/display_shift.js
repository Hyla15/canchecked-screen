// The Display tab's "Shift lights" card: on or off, and the RPM to shift at; the rest follows
// from that (model/shift_light.js).

import {
  RPM_DEFAULT, RPM_MAX, RPM_MIN, dotColor, normalizeShiftLight, stepSummary,
} from '../model/shift_light.js';
import { field, h, replace, svg, switchRow } from '../ui.js';

export function createShiftCard({ st, changed }) {
  const el = h('details', { class: 'card' });

  function render() {
    const d = st.draft;
    const open = el.open;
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
    replace(el,
      h('summary', null, `Shift lights${cur.enabled ? `: shift at ${cur.rpm} rpm` : ''}`),
      h('div', { class: 'stack' },
        switchRow('Shift lights', cur.enabled, (on) => set({ enabled: on }),
          'Eleven dots along the top edge of the screen, on every page. They come on from the outside in as the RPM rises, and all of them flash when it is time to shift.'),
        cur.enabled ? field(`Shift at (${RPM_MIN} to ${RPM_MAX} rpm)`, input) : null,
        cur.enabled ? shiftLegend(cur.rpm) : null,
        noRpm ? h('div', { class: 'banner banner-warn' }, 'The active profile has no RPM, so the shift lights stay off.') : null,
        cur.enabled ? h('p', { class: 'small muted' }, 'A light that is off shows nothing, so the dots only cover what is under them while they are on. Try them with Demo on the Live tab.') : null));
    el.open = open;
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

  return { el, render };
}
