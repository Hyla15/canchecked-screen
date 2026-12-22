// The Display tab's "Startup screen" card: which animation (or none) and for how long, with a
// moving preview of what the dashboard plays. "Your own" converts a picture or GIF here and
// uploads it (pages/picture_upload.js).

import { api, download } from '../api.js';
import { decodeAnimation } from '../model/boot_anim.js';
import { ANIMALS, SECONDS_MAX, SECONDS_MIN, normalizeStartup } from '../model/startup.js';
import { screenOf } from '../model/startup_upload.js';
import { animationView, builtSummary, createPictureUpload } from './picture_upload.js';
import { ask, field, h, replace, segmented, switchRow } from '../ui.js';

export function createStartupCard({ st, changed, toast }) {
  const el = h('details', { class: 'card' });

  const startupLoads = new Map();  // name -> the request for it
  const own = createPictureUpload(() => render());  // "Your own": a picture being chosen
  function render() {
    const d = st.draft;
    const cur = normalizeStartup(d.startup);
    const set = (next) => {
      d.startup = normalizeStartup({ ...cur, ...next });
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
    replace(el,
      h('summary', null, `Startup screen: ${on ? `${chosen.label.toLowerCase()}, ${cur.seconds} s` : 'off'}${cur.sweep ? ', needle sweep' : ''}`),
      h('div', { class: 'stack' },
        segmented([...choices, { value: 'off', label: 'Off' }], cur.animation, (animation) => set({ animation }), { wrap: true }),
        cur.animation === 'custom' ? renderOwn()
          : on ? animationView(loadStartup(cur.animation), `The ${chosen.label.toLowerCase()} spinning`, screenOf(st.device)) : null,
        on ? field(`At most ${cur.seconds} ${cur.seconds === 1 ? 'second' : 'seconds'}`, seconds) : null,
        h('p', { class: 'small muted' }, on
          ? 'Plays when the dashboard is switched on, while it connects to the ECU. A click on the knob, a touch gesture on the screen or a button on the Live tab skips it. After a crash or a voltage dip it is left out, so the values come back at once.'
          : 'The dashboard shows its first page as soon as it is switched on.'),
        switchRow('Needle sweep', !!cur.sweep, (sweep) => set({ sweep }),
          'When the first page comes on, the needles and arcs of its gauges go to the end of their scale and back, in about a second. The numbers keep showing the real values. An alert or another page ends it at once.')));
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
    if (own.state) {
      replace(box, ...own.view(screen, () => uploadPicture()));
      return box;
    }
    const pickInput = h('input', {
      type: 'file', accept: 'image/*,.gif', hidden: true,
      onchange: () => {
        if (pickInput.files[0]) own.choose(pickInput.files[0], { screen, fit: 'whole', maxMs: SECONDS_MAX * 1000 });
      },
    });
    const note = h('p', { class: 'small muted' }, 'Looking on the dashboard…');
    const remove = h('button', { type: 'button', class: 'ghost', hidden: true, onclick: () => removePicture() }, 'Remove');
    const choose = h('button', { type: 'button', onclick: () => pickInput.click() }, 'Choose a picture or GIF');
    replace(box, h('div', null), note, h('div', { class: 'row' }, choose, remove, pickInput));
    loadStartup('custom').then((anim) => {
      if (!anim) {
        note.textContent = 'No picture on the dashboard yet. Choose one from your phone: a photo, a logo or an animated GIF. It is made to fit here and then uploaded; the dashboard keeps it, also through updates.';
        return;
      }
      box.firstChild.replaceWith(animationView(anim, 'Your own picture', screen));
      note.textContent = `On the dashboard: ${builtSummary(anim, screen)}`;
      choose.textContent = 'Choose another';
      remove.hidden = false;
    }, () => { note.textContent = 'The dashboard could not be reached.'; });
    return box;
  }

  async function uploadPicture() {
    if (!(await own.send('/api/startup/custom'))) return;
    startupLoads.delete('custom');
    render();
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
    render();
  }

  return { el, render };
}
