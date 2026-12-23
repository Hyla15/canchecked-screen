// The Display tab's "Screen" card: brightness, rotation and touch, which the dashboard takes at
// once, and the refresh speed and pixel shift, which are saved with the rest of the draft.

import { api } from '../api.js';
import { debounce, field, h, replace, segmented, switchRow } from '../ui.js';
import { HOT, REFRESH_MAX, clampRefresh, hotOf, refreshText } from '../model/screen.js';

// What the gestures do (dashcore/touch_gestures.h).
const TOUCH_HINT = 'Swipe left or right for the next or the previous page, up or down for brighter or darker: keep the finger on the screen to go on. Tap twice for what a click on the knob does.';

export function createScreenCard({ st, changed, toast, renderAll, schedulePreview }) {
  const el = h('details', { class: 'card' });

  const sendBrightness = debounce(async (v) => {
    try {
      await api('PUT', '/api/device', { brightness: v });
    } catch (e) {
      toast(e.message, 'bad');
    }
  }, 120);

  // `hot`: what changes of it. The switch shows what the dashboard has, also when that was refused.
  async function sendHot(hot) {
    try {
      st.device = await api('PUT', '/api/device', { hot });
    } catch (e) {
      toast(e.message, 'bad');
    }
    render();
  }
  const sendHotLimit = debounce((limitC) => sendHot({ limitC }), 300);

  function hotSettings() {
    const hot = hotOf(st.device);
    const toggle = switchRow('Dim the screen when the display gets too hot', hot.dim, (dim) => sendHot({ dim }),
      'For a hot car. It gets brighter again by itself once it has cooled down. This is about the display itself, not about your engine.');
    if (!hot.dim) return toggle;
    const label = h('span', null, `Too hot from ${hot.limitC} °C`);
    const limit = h('input', {
      type: 'range', min: HOT.min, max: HOT.max, step: 1, value: String(hot.limitC), 'aria-label': 'Too hot from',
      oninput: () => {
        label.textContent = `Too hot from ${limit.value} °C`;
        sendHotLimit(Number(limit.value));
      },
    });
    return [toggle, h('label', { class: 'field' }, label, limit,
      h('div', { class: 'small muted' }, 'How warm it is now: Update tab, Device, "Temperature of the display itself".'))];
  }

  function render() {
    const d = st.draft;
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
    const touch = switchRow('Touch screen', dev.touch !== false, async (on) => {
      try {
        st.device = await api('PUT', '/api/device', { touch: on });
      } catch (e) {
        toast(e.message, 'bad');
        render();  // the switch as it is on the dashboard
      }
    }, TOUCH_HINT);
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
    replace(el,
      h('summary', null, 'Screen'),
      h('div', { class: 'stack' },
        h('label', { class: 'field' }, label, bright),
        field('Rotation', rotation, 'Turns the picture in quarter turns, for how the screen is mounted.'),
        h('div', { 'data-keep': 'touch' }, touch),
        h('div', { 'data-keep': 'hot', class: 'stack' }, hotSettings()),
        h('p', { class: 'small muted' }, 'Everything above changes at once and is saved by itself.'),
        h('label', { class: 'field' }, refreshLabel, refreshInput, refreshNote,
          h('div', { class: 'small muted' }, '0 is calm (one new number every 2 seconds), 10 shows every change. Averaging keeps values like AFR readable. The big value always runs at full speed.')),
        h('div', { 'data-keep': 'pixel-shift' }, switchRow('Pixel shift', d.pixelShift !== false, (on) => { d.pixelShift = on; changed({ pages: false, editor: false }); },
          'Moves the picture a few pixels now and then, so the AMOLED screen does not burn in.'))));
  }

  return { el, render };
}
