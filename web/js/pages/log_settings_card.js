// The Logs tab's card with what is logged (display.json "log", model/log_settings.js). It saves by itself, as it is only
// about this tab; the draft of the Display tab gets the same settings.

import { api, screenToChange } from '../api.js';
import { LOG_MB, LOG_MINUTES, LOG_RATE, MAX_LOG_VALUES, draftWithLog, logKeys, logOf, setLog } from '../model/log_settings.js';
import { MOTION, catalogEntry, differenceKey, differencesOf } from '../model/own_values.js';
import { valueDisplay } from '../model/screen.js';
import { loadDraft, saveDraft } from '../store.js';
import { field, h, replace, segmented, switchRow } from '../ui.js';

export const DISPLAY_DRAFT = 'display';

/** `saved(config, gen)`: display.json as it is now. */
export function createLogSettingsCard({ toast, saved }) {
  const el = h('details', { class: 'card' });
  let screen = null;
  let kept = null;  // the settings of the logs as they are on the dashboard
  let cat = null;
  let saving = false;
  let again = false;
  let choosing = false;  // the list with all the values is open

  function setScreen(config, catalog) {
    if (saving) return;
    screen = config;
    kept = structuredClone(logOf(config));
    cat = catalog;
    draw();
  }

  // One after the other, and the last one has everything.
  async function save() {
    if (saving) { again = true; return; }
    saving = true;
    try {
      do {
        again = false;
        const log = logOf(screen);
        // What is on the dashboard now with these settings: somebody else may have changed a page.
        const now = await screenToChange();
        setLog(now.config, log);
        const res = await api('PUT', '/api/screen', JSON.stringify(now.config));
        kept = structuredClone(log);
        const draft = draftWithLog(loadDraft(DISPLAY_DRAFT), now.config);
        if (draft) saveDraft(DISPLAY_DRAFT, draft);
        if (res.warnings?.length) toast(`Saved. Note: ${res.warnings.join(' ')}`, 'ok', 7000);
        else if (!again) toast('Saved.', 'ok', 1500);
        if (!again) screen = now.config;
      } while (again);
    } catch (e) {
      toast(`Not saved: ${e.message}`, 'bad', 6000);
      again = false;
      setLog(screen, kept);  // no switch that looks saved
      draw();
    } finally {
      saving = false;
    }
    await saved();
  }

  function change(part) {
    setLog(screen, { ...logOf(screen), ...part });
    draw();
    save();
  }

  // Every value there is: those of the list first, then the rest of the profile, the G-forces and the differences.
  function choices() {
    const keys = [...screen.values.map((v) => v.key), ...(cat?.values || []).map((v) => v.key), ...MOTION.map((m) => m.key),
      ...differencesOf(screen).map((d) => differenceKey(d.id)), ...logOf(screen).values];
    return [...new Set(keys)].map((key) => ({ key, ...valueDisplay(key, screen, cat), there: !!catalogEntry(key, screen, cat)?.available }));
  }

  function values(log) {
    const mine = log.values.length > 0;
    const all = choices();
    const nameOf = (key) => all.find((c) => c.key === key)?.label || key;
    const keys = logKeys(screen);
    const missing = keys.filter((key) => !all.find((c) => c.key === key)?.there);
    return [
      h('div', { class: 'field' }, h('span', null, 'Values'),
        segmented([{ value: false, label: 'Those of the value list' }, { value: true, label: 'Choose' }], mine, (own) => {
          choosing = own;
          change({ values: own ? keys.filter((k) => !missing.includes(k)) : [] });
        }, { label: 'Which values are logged' })),
      h('p', { class: 'small muted' }, `${keys.length} of at most ${MAX_LOG_VALUES}: ${keys.map(nameOf).join(', ') || 'none'}.`),
      missing.length ? h('p', { class: 'small warn-text' }, `Not in this profile, so not in the logs: ${missing.map(nameOf).join(', ')}.`) : null,
      mine ? h('details', { open: choosing, ontoggle: (e) => { choosing = e.target.open; } }, h('summary', { class: 'small' }, 'Choose the values'),
        h('div', { class: 'log-values' }, all.map((c) => {
          const on = log.values.includes(c.key);
          return h('label', { class: 'check' },
            h('input', {
              type: 'checkbox', checked: on, disabled: (!on && log.values.length >= MAX_LOG_VALUES) || (on && log.values.length === 1),
              onchange: (e) => change({ values: e.target.checked ? [...log.values, c.key] : log.values.filter((k) => k !== c.key) }),
            }), h('span', null, c.label, c.unit ? h('span', { class: 'muted' }, ` ${c.unit}`) : null, c.there ? null : h('span', { class: 'muted' }, ' (not there)')));
        }))) : null,
    ];
  }

  function number(label, value, { min, max }, key, hint) {
    const input = h('select', { onchange: () => change({ [key]: Number(input.value) }) },
      Array.from({ length: max - min + 1 }, (_, i) => h('option', { value: String(min + i), selected: min + i === value }, String(min + i))));
    return field(label, input, hint);
  }

  function draw() {
    if (!screen) return;
    const log = logOf(screen);
    const { open } = el;
    replace(el, h('summary', null, h('h2', null, 'What is logged')),
      h('div', { class: 'stack' },
        switchRow('Keep the last minutes of every drive', log.auto, (auto) => change({ auto }), 'By itself, of the last three drives. A drive shorter than a minute does not count. Nothing is written while the ECU sends nothing.'),
        log.auto ? h('div', { class: 'field' }, h('span', null, 'Minutes'), segmented(LOG_MINUTES.map((value) => ({ value, label: String(value) })), log.minutes, (minutes) => change({ minutes }), { label: 'Minutes of a drive that are kept' })) : null,
        values(log),
        h('div', { class: 'grid2' },
          number('Times a second', log.rate, LOG_RATE, 'rate'),
          number('MB for recorded and saved logs', log.maxMB, LOG_MB, 'maxMB')),
        h('p', { class: 'small muted' }, 'More values and more often takes more room: ten times a second with sixteen values is about 1 MB in an hour and a half.'),
        switchRow('Marks and recording on the screen', log.touch, (touch) => change({ touch }), 'Hold a finger on it: a second for a mark, two seconds and a half to start or stop recording.')));
    el.open = open;
  }

  return { el, setScreen };
}
