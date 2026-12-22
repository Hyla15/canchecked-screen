// The Display tab's "Motion sensor" card: how the dashboard sits in the car, for the G-forces (the
// G-meter, and the values G lat, G long and G total). The dashboard takes it at once and keeps it with
// its own settings (device.json), as it goes with the car and not with the screen's pages.

import { api } from '../api.js';
import { ask, field, h, replace, segmented } from '../ui.js';
import { FILTERS, MAX_TURN, motionOf, motionState } from '../model/motion.js';

export function createMotionCard({ st, toast }) {
  const el = h('details', { class: 'card' });
  let problem = '';  // why it could not be levelled

  // Sends a change; the card then shows what the dashboard has.
  async function send(change, done) {
    try {
      st.device = await change();
      problem = '';
      if (done) toast(done, 'ok');
    } catch (e) {
      if (e.status === 409) problem = e.message;
      else toast(e.message, 'bad');
    }
    render();
  }

  async function level() {
    const ok = await ask({
      title: 'Level the motion sensor?',
      body: 'The car must stand still on a flat place, with everybody in it who will drive along. The engine may run. The screen can sit at any angle, but leave it where it is after this.',
      ok: 'Level now',
    });
    if (ok) await send(() => api('POST', '/api/device/level'), 'Levelled. The G-forces are 0 now while the car stands still.');
  }

  function render() {
    const m = motionOf(st.device);
    if (!m) {  // a dashboard with older software, while its page is newer
      replace(el);
      el.hidden = true;
      return;
    }
    el.hidden = false;
    const turn = h('input', {
      type: 'number', inputMode: 'numeric', min: -MAX_TURN, max: MAX_TURN, step: 1, value: String(m.turn), disabled: !m.sensor,
      onchange: () => {
        const v = Math.round(Number(turn.value));
        if (turn.value === '' || !Number.isFinite(v) || Math.abs(v) > MAX_TURN) turn.value = String(m.turn);
        else send(() => api('PUT', '/api/device', { motion: { turn: v } }));
      },
    });
    const { text, good } = motionState(m);
    replace(el,
      h('summary', null, 'Motion sensor'),
      h('div', { class: 'stack' },
        h('p', { class: 'small muted' }, 'The dashboard measures the G-forces of the car itself, for the G-meter of a "Your own" page and for the values G lat, G long and G total.'),
        h('p', { class: good ? 'small' : 'small warn-text', 'data-motion': 'state' }, text),
        problem ? h('div', { class: 'banner banner-warn', role: 'alert' }, problem) : null,
        h('div', { class: 'row', 'data-keep': 'level' },
          h('button', { class: m.levelled ? '' : 'primary', disabled: !m.sensor, onclick: level }, m.levelled ? 'Level again…' : 'Level now…')),
        field('Screen turned (degrees)', turn,
          'It is taken to look straight back, at the driver. Turned towards the right-hand side of the car: how many degrees. Towards the left-hand side: the same with a minus. A screen that lies flat has its lower edge at the driver.'),
        h('div', { class: 'field' }, h('span', null, 'Vibrations'),
          segmented(FILTERS, m.filter, (filter) => send(() => api('PUT', '/api/device', { motion: { filter } })), { label: 'Vibrations' }),
          h('div', { class: 'small muted', style: { marginTop: '4px' } }, 'Calm takes nearly all of the shaking of the engine and the road out. Quick also shows what is over in a moment, and shakes more.')),
        h('p', { class: 'small muted' }, 'These settings change at once and are saved by themselves.')));
  }

  return { el, render };
}
