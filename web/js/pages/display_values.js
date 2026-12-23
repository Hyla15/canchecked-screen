// The Display tab's "Values and alerts" card: the values in the order the pages that choose automatically
// take them, each with its label, unit, decimals, gauge range and alerts, and adding a value
// (from the catalog, or any signal of the profile, or one minus another).

import { loadSignals as loadProfileSignals } from '../model/signals.js';
import { gaugeScale } from '../model/gauge.js';
import {
  MAX_DIFFERENCES, addDifference, differenceChoices, differenceOf, coldLooksAt, differencesOf, firstDifference, fromCan, isUsed, ownEntry, rulesLookingAt,
  removeDifference, setDifference,
} from '../model/own_values.js';
import { logLooksAt, logOf } from '../model/log_settings.js';
import { setUnitOf, shownUnit, unitForAll, unitKind } from '../model/shown_unit.js';
import { shownNumber } from '../profile/units.js';
import { ask, field, focusOn, h, numberField, replace, switchRow } from '../ui.js';
import { gradientEditor } from './gradient_editor.js';
import {
  ALERT_SHOW_S, ALERT_STYLES, PEAKS, MAX_ALERTS, MAX_ALERT_BITS, MAX_ALERT_FOR_S, MAX_ALERT_SHOW_S, MAX_ALERT_TEXT,
  addAlert, addValue, addableValues,
  alertSummary, bitNames, conditionValues, findSignalDef, moveItem, removeAlert, removeValue, setAlert,
  setAlertCondition, setSignalLostAlert, setValueEnabled, setValueOverride, signalLostAlert, tooWideForBits, valueDisplay,
} from '../model/screen.js';

export function createValuesCard({ st, changed, toast }) {
  const el = h('details', { class: 'card' });

  // The profile's signals, loaded the first time they are needed.
  async function loadSignals() {
    if (!st.signals) st.signals = await loadProfileSignals(st.cat);
    return st.signals;
  }

  function render() {
    const d = st.draft;
    const rows = d.values.map((v, i) => {
      const disp = valueDisplay(v.key, d, st.cat);
      const on = v.enabled !== false;
      const title = h('div', { class: 'title' }, disp.label, disp.available ? null : h('span', { class: 'badge warn' }, 'No data'));
      const item = h('div', { class: `item${on ? '' : ' off'}` });
      const toggle = h('input', {
        type: 'checkbox', role: 'switch', checked: on, 'aria-label': `Show ${disp.label}`,
        onchange: () => { setValueEnabled(d, i, toggle.checked); changed({ values: true }); },
      });
      const head = h('div', { class: 'row' },
        h('button', {
          class: 'ghost grow', style: { textAlign: 'left', padding: '0' }, 'aria-expanded': String(st.openValue === v.key),
          onclick: () => { st.openValue = st.openValue === v.key ? null : v.key; render(); },
        }, title, h('div', { class: 'sub' }, `${sourceText(v.key)}${disp.unit ? ` · ${disp.unit}` : ''} · ${disp.decimals} decimals`),
        v.alerts && v.alerts.length ? h('div', { class: 'sub', style: { color: 'var(--warn)' } }, `Alerts: ${alertSummary(v.alerts,
          (key) => valueDisplay(key, d, st.cat).label, (limit, key = v.key) => shownNumber(shownUnit(key, d), limit))}`) : null),
        h('label', { class: 'switch' }, toggle));
      item.append(head);
      if (st.openValue === v.key) {
        const shownIn = shownUnit(v.key, d);
        // Without what the fields below change: the defaults in the unit it is shown in.
        const plain = { units: d.units, differences: d.differences, values: [{ key: v.key, unit: v.unit, showIn: v.showIn }] };
        const base = valueDisplay(v.key, plain, st.cat);
        const label = h('input', { type: 'text', value: v.label || '', placeholder: base.label, maxLength: 24,
          oninput: () => { setValueOverride(d, i, 'label', label.value); title.firstChild.textContent = label.value || base.label; changed({ pages: false, editor: false }); } });
        const dec = h('input', { type: 'number', inputMode: 'numeric', min: 0, max: 6, step: 1, value: Number.isFinite(v.decimals) ? String(v.decimals) : '', placeholder: String(base.decimals),
          oninput: () => { setValueOverride(d, i, 'decimals', dec.value); changed({ pages: false, editor: false }); } });
        const peak = h('select', { onchange: () => { setValueOverride(d, i, 'peak', peak.value); changed(); } },
          PEAKS.map((p) => h('option', { value: p.value, selected: p.value === (v.peak || '') }, p.label)));
        const scale = gaugeScale(v.key, plain, st.cat);
        const own = gaugeScale(v.key, { differences: d.differences, values: [] }, st.cat);
        const scaleNote = h('div', { class: 'small muted', style: { marginTop: '4px' } });
        const showScaleNote = () => {
          const ok = endsOk();
          scaleNote.textContent = ok
            ? 'For the gauges of this value. Empty: the usual range. Its alert limits colour the scale.'
            : 'The end must be above the start; until then the gauge uses the usual range.';
          scaleNote.classList.toggle('warn-text', !ok);
        };
        const endsOk = () => (Number.isFinite(v.gaugeMin) ? v.gaugeMin : own.min) < (Number.isFinite(v.gaugeMax) ? v.gaugeMax : own.max);
        // What the gauge does: an end that was typed in another unit has become a round number.
        const now = endsOk() ? gaugeScale(v.key, d, st.cat) : { min: shownNumber(shownIn, v.gaugeMin), max: shownNumber(shownIn, v.gaugeMax) };
        const gaugeEnd = (fieldName, value, base) => h('input', {
          type: 'text', inputMode: 'decimal', value: Number.isFinite(v[fieldName]) ? String(value) : '', placeholder: String(base),
          oninput: (e) => { setValueOverride(d, i, fieldName, e.target.value); showScaleNote(); changed({ pages: false, editor: true }); },
        });
        showScaleNote();
        const isOwn = !fromCan(v.key);
        item.append(h('div', { class: 'edit stack' },
          differenceFields(v.key),
          field('Label', label, isOwn ? '' : 'Empty: the name from the profile.'),
          unitField(i),
          field('Decimals', dec),
          v.auto === false ? switchRow('Also on pages that choose their values themselves', false, () => { delete v.auto; changed({ values: true }); },
            'It came with a page from a file, so it is only on the pages where you put it.') : null,
          field('Also show', peak, 'A number has it behind its label, a gauge as a mark on its scale. A click on the knob, a double tap on the screen or the middle button on the Live tab starts it again.'),
          h('div', null, h('div', { class: 'grid2' },
            field('Gauge from', gaugeEnd('gaugeMin', now.min, scale.min)), field('Gauge to', gaugeEnd('gaugeMax', now.max, scale.max))), scaleNote),
          gradientEditor({
            gradient: v.gradient, unit: shownIn, text: disp.unit, scale: own,
            onChange: (g, live) => { if (g) v.gradient = g; else delete v.gradient; changed({ pages: false, editor: true, values: !live }); },
          }),
          alertsEditor(i, disp.unit),
          h('div', { class: 'row' },
            h('button', { class: 'small', disabled: i === 0, onclick: () => { moveItem(d.values, i, -1); changed({ values: true }); } }, '↑ Earlier'),
            h('button', { class: 'small', disabled: i === d.values.length - 1, onclick: () => { moveItem(d.values, i, 1); changed({ values: true }); } }, '↓ Later'),
            h('span', { class: 'grow' }),
            h('button', { class: 'small danger', onclick: () => remove(i) }, 'Remove'))));
      }
      return item;
    });

    const addSel = h('select', { 'aria-label': 'Value to add' }, h('option', { value: '' }, 'Add a value…'));
    const fillAdd = () => {
      const list = addableValues(d, st.cat, st.signals);
      replace(addSel, h('option', { value: '' }, 'Add a value…'));
      const groups = new Map();
      for (const a of list) {
        if (!groups.has(a.group)) groups.set(a.group, []);
        groups.get(a.group).push(a);
      }
      for (const [g, items] of groups) {
        addSel.append(h('optgroup', { label: g }, items.map((a) => h('option', { value: a.key }, a.label))));
      }
      if (!st.signals) addSel.append(h('option', { value: '__signals' }, 'Show all signals of the profile…'));
    };
    fillAdd();
    addSel.addEventListener('change', async () => {
      const key = addSel.value;
      if (!key) return;
      if (key === '__signals') {
        await loadSignals();
        fillAdd();
        focusOn(addSel);
        return;
      }
      const i = addValue(d, key);
      st.openValue = d.values[i].key;
      changed({ values: true });
    });

    const alerts = d.values.reduce((n, v) => n + (v.enabled !== false && v.alerts ? v.alerts.length : 0), 0);
    replace(el,
      h('summary', null, `Values and alerts (${d.values.filter((v) => v.enabled !== false).length} on, ${alerts === 1 ? '1 alert' : `${alerts || 'no'} alerts`})`),
      h('p', { class: 'small muted' }, 'Tap a value for its name, its decimals and its alerts: a warning when it gets too high or too low. The order counts: pages that choose automatically take values from the top. A value that is off is never shown. A value from the DBC starts to show after saving.'),
      h('div', { class: 'list' }, rows),
      h('div', { style: { marginTop: '12px' } }, addSel),
      h('div', { class: 'row', style: { marginTop: '8px' } }, minusButton()),
      h('div', { style: { marginTop: '12px' }, 'data-keep': 'signal-lost' }, signalLost()));
  }

  // Where a value comes from, for the list: its key, or what a difference is of.
  function sourceText(key) {
    const d = differenceOf(key, st.draft);
    if (!d) return key;
    const label = (of) => valueDisplay(of, { values: [] }, st.cat).label;
    return `${label(d.a)} minus ${label(d.b)}`;
  }

  // Adds a value that is one minus another, with two that this profile has.
  function minusButton() {
    const d = st.draft;
    const first = firstDifference(d, st.cat);
    const full = differencesOf(d).length >= MAX_DIFFERENCES;
    return [
      h('button', {
        class: 'small', disabled: !first,
        onclick: () => {
          const key = addDifference(d, first);
          addValue(d, key);
          st.openValue = key;
          changed({ values: true });
        },
      }, '+ One value minus another'),
      full ? h('span', { class: 'small muted' }, `There are ${MAX_DIFFERENCES}, the most there can be.`) : null,
    ];
  }

  // Which two values a difference is of; nothing for any other value.
  function differenceFields(key) {
    const d = st.draft;
    const pair = differenceOf(key, d);
    if (!pair) return null;
    const select = (side, choices, label) => {
      const known = choices.some((e) => e.key === pair[side]);
      const sel = h('select', {
        'aria-label': label,
        onchange: () => { setDifference(d, st.cat, key, side, sel.value); changed({ values: true }); },
      }, known ? null : h('option', { value: pair[side], selected: true }, `${valueDisplay(pair[side], { values: [] }, st.cat).label} (not in this profile)`),
      choices.map((e) => h('option', { value: e.key, selected: e.key === pair[side] }, e.available ? e.label : `${e.label} (not in this profile)`)));
      return sel;
    };
    const entry = ownEntry(key, d, st.cat);
    return h('div', { 'data-keep': `minus-${key}` },
      h('div', { class: 'grid2' },
        field('Value', select('a', differenceChoices(d, st.cat), 'The value')),
        field('Minus', select('b', differenceChoices(d, st.cat, pair.a), 'The value that is taken off'))),
      h('p', { class: 'small muted' }, 'Only two values of the same kind. A signal from the DBC is in these lists once it is in the value list and saved. While one of the two does not come in, the screen shows "--".'),
      entry.available ? null : h('p', { class: 'small warn-text' }, 'This profile does not have both values, so there is no difference to show.'));
  }

  // A difference goes everywhere at once: its number is free for the next one.
  async function remove(i) {
    const d = st.draft;
    const { key } = d.values[i];
    if (differenceOf(key, d)) {
      const { label } = valueDisplay(key, d, st.cat);
      const cold = coldLooksAt(d, key);
      const rules = rulesLookingAt(d, key);
      const uses = [
        isUsed(d, key) ? 'It also goes from the pages and the alerts that use it.' : '',
        rules.length ? `${rules.length > 1 ? `Rules ${rules.join(', ')} under` : `Rule ${rules[0]} under`} "Pages that switch by themselves" ${rules.length > 1 ? 'look at it and go' : 'looks at it and goes'} too.` : '',
        cold ? 'The cold engine (under Shift lights) looks at it: that is switched off.' : '',
        logLooksAt(d, key) ? `The logs do not have it any more${logOf(d).values.length === 1 ? ', and have the value list again, as it was the only one' : ''}.` : '',
      ].filter(Boolean).join(' ');
      if (uses && !(await ask({ title: `Remove "${label}"?`, body: uses, ok: 'Remove', danger: true }))) return;
      removeDifference(d, key);
      if (cold) toast(`The cold engine is off now: it looked at "${label}". Choose another value under Shift lights to turn it on again.`, 'info', 8000);
    } else {
      removeValue(d, i);
    }
    st.openValue = null;
    changed({ values: true });
  }

  // The alarm for a signal that is gone: one switch for the whole screen.
  function signalLost() {
    const d = st.draft;
    const rpm = (st.cat?.channels || []).find((c) => c.id === 'rpm');
    return [
      switchRow('Alarm when a signal is lost', signalLostAlert(d), (on) => {
        setSignalLostAlert(d, on);
        changed({ pages: false, editor: false });
      }, 'While the engine runs: when a value with alerts, or one that an alert depends on, stops coming in, and when there is no CAN data at all. On every page, and it looks like the strongest alert that needs the signal.'),
      rpm && !rpm.mapped ? h('p', { class: 'small warn-text' }, 'The active profile has no RPM, so the dashboard cannot tell whether the engine runs: this alarm then also comes when you switch the ignition off, and shows for 30 seconds at most.') : null,
    ];
  }

  // The unit of value `i`: a list for a temperature, a pressure or the speed, which are converted;
  // for anything else a text behind the number.
  function unitField(i) {
    const d = st.draft;
    const v = d.values[i];
    const kind = unitKind(v.key, d);
    if (!kind) {
      const text = h('input', {
        type: 'text', value: v.unit || '', maxLength: 12,
        placeholder: valueDisplay(v.key, { differences: d.differences, values: [] }, st.cat).unit || '(none)',
        oninput: () => { setValueOverride(d, i, 'unit', text.value); changed({ pages: false, editor: false }); },
      });
      return field('Unit', text);
    }
    const sel = h('select', { onchange: () => { setUnitOf(d, i, sel.value); changed({ values: true }); } },
      v.unit ? h('option', { value: '', selected: true, disabled: true }, `"${v.unit}", as you typed it`) : null,
      h('option', { value: '', selected: !v.unit && !v.showIn }, `As the whole dashboard (${unitForAll(d, kind).text})`),
      kind.units.map((u) => h('option', { value: u.id, selected: !v.unit && v.showIn === u.id }, u.text)));
    return h('div', { 'data-keep': `unit-${v.key}` }, field('Unit', sel),
      v.unit ? h('p', { class: 'small warn-text' }, `"${v.unit}" is only a text: the number is not converted. Choose a unit from the list to convert it, unless the profile does that already (a conversion you typed there).`) : null);
  }

  // Alert rules of value `i`: above/below a limit, maybe only if another value is too and
  // only when it lasts, how it shows, which colour.
  function alertsEditor(i, unit) {
    const d = st.draft;
    const box = h('div', { class: 'stack' });
    const edited = () => changed({ pages: false, editor: false });
    // A field for a number; `set` answers whether it took what was typed.
    const number = (value, label, set, props) => numberField(value, label, (text) => {
      const ok = set(text);
      if (ok) edited();
      return ok;
    }, props).el;
    // "Only if RPM is | above | 500 rpm".
    const conditionRows = (a, j) => {
      const key = a.if ? a.if.key : '';
      const choices = conditionValues(d, st.cat, d.values[i].key);
      if (key && !choices.some((c) => c.key === key)) choices.push({ key, label: valueDisplay(key, d, st.cat).label });
      const sel = h('select', {
        'aria-label': 'Condition',
        onchange: () => { setAlertCondition(d, i, j, 'key', sel.value); edited(); draw(); },
      }, h('option', { value: '' }, 'Always'),
      choices.map((c) => h('option', { value: c.key, selected: c.key === key }, `Only if ${c.label} is`)));
      if (!key) return [h('div', { class: 'row' }, sel)];
      const when = h('select', {
        'aria-label': 'When the condition is true',
        onchange: () => { setAlertCondition(d, i, j, 'when', when.value); edited(); },
      }, h('option', { value: 'above', selected: a.if.when !== 'below' }, 'above'),
      h('option', { value: 'below', selected: a.if.when === 'below' }, 'below'));
      const other = valueDisplay(key, d, st.cat);
      return [
        h('div', { class: 'row' }, sel),
        h('div', { class: 'row' }, when,
          number(shownNumber(shownUnit(key, d), a.if.limit), 'Limit of the condition', (text) => setAlertCondition(d, i, j, 'limit', text)),
          other.unit ? h('span', { class: 'muted' }, other.unit) : null),
        other.available ? null : h('p', { class: 'small warn-text' }, `There is no data for ${other.label} in this profile (a value you just added gets it after saving). Without it this alert never shows.`),
      ];
    };
    // Bit names from the DBC (signals.json), for bit masks such as EPS_Ev_Msk.
    const entry = st.cat?.values?.find((c) => c.key === d.values[i]?.key);
    let names = {};
    let tooWide = false;
    const lookUp = () => {
      const signal = findSignalDef(st.signals, entry);
      tooWide = tooWideForBits(signal);
      names = bitNames(signal);
    };
    if (entry && entry.signal) {
      if (st.signals) lookUp();
      else {
        loadSignals().then(() => {
          lookUp();
          if (tooWide || Object.keys(names).length) draw();  // not for nothing: somebody may be typing by now
        });
      }
    }
    const draw = () => {
      const v = d.values[i];
      const list = (v && v.alerts) || [];
      const hasNames = Object.keys(names).length > 0;
      replace(box,
        h('h3', null, 'Alerts'),
        list.length ? null : h('p', { class: 'small muted' }, hasNames && !tooWide
          ? 'Colour the number, its background or the whole screen, or let the screen flash, when one of these bits is on, or when the value is too high or too low.'
          : 'Colour the number, its background or the whole screen, or let the screen flash, when this value is too high or too low.'),
        list.map((a, j) => {
          const when = h('select', {
            'aria-label': 'When',
            onchange: () => {
              setAlert(d, i, j, 'when', when.value);
              // A bit with a name from the DBC: that name is a good alert text.
              if (when.value === 'bit' && !a.text && names[0]) setAlert(d, i, j, 'text', names[0]);
              edited();
              draw();
            },
          },
          h('option', { value: 'above', selected: a.when === 'above' || !a.when }, 'Above'),
          h('option', { value: 'below', selected: a.when === 'below' }, 'Below'),
          h('option', { value: 'bit', selected: a.when === 'bit', disabled: tooWide && a.when !== 'bit' },
            tooWide ? `Bit is on (not for more than ${MAX_ALERT_BITS} bits)` : 'Bit is on'));
          const textInput = h('input', {
            type: 'text', value: a.text || '', maxLength: MAX_ALERT_TEXT, placeholder: 'Text on the screen (optional)',
            'aria-label': 'Text on the screen', autocapitalize: 'characters',
            oninput: () => { setAlert(d, i, j, 'text', textInput.value); edited(); },
          });
          let target;
          if (a.when === 'bit') {
            target = hasNames
              ? h('select', {
                'aria-label': 'Bit',
                onchange: () => {
                  const old = names[a.bit];
                  setAlert(d, i, j, 'bit', target.value);
                  if (!a.text || a.text === old) { setAlert(d, i, j, 'text', names[a.bit] || ''); textInput.value = a.text || ''; }
                  edited();
                },
              }, Array.from({ length: 32 }, (_, b) => b).filter((b) => names[b] || b === a.bit)
                .map((b) => h('option', { value: String(b), selected: b === a.bit }, names[b] ? `${b}: ${names[b]}` : `Bit ${b}`)))
              : number(a.bit ?? 0, 'Bit number (0 to 31)', (text) => setAlert(d, i, j, 'bit', text), { min: 0, max: 31, step: 1, allowed: '0 to 31' });
          }
          const limit = a.when === 'bit' ? null : number(shownNumber(shownUnit(v.key, d), a.limit), 'Limit', (text) => setAlert(d, i, j, 'limit', text));
          const style = h('select', { 'aria-label': 'How it shows', onchange: () => { setAlert(d, i, j, 'style', style.value); edited(); } },
            ALERT_STYLES.map((s) => h('option', { value: s.value, selected: s.value === a.style }, s.label)));
          const color = h('input', { type: 'color', value: (a.color || '#FF0000').toLowerCase(), 'aria-label': 'Alert colour',
            oninput: () => { setAlert(d, i, j, 'color', color.value); edited(); } });
          return h('div', { class: 'alert-rule' },
            a.when === 'bit'
              ? [h('div', { class: 'row' }, when), h('div', { class: 'row' }, target)]  // bit names need the width
              : h('div', { class: 'row' }, when, limit, unit ? h('span', { class: 'muted' }, unit) : null),
            a.when === 'bit' && tooWide ? h('p', { class: 'small warn-text' }, `This value has more than ${MAX_ALERT_BITS} bits, and the dashboard cannot tell the bits apart then: this alert can come on for another bit. Use Above or Below, or remove it.`) : null,
            conditionRows(a, j),
            h('div', { class: 'row' }, h('span', { class: 'small muted' }, 'Comes on after'),
              number((a.forMs || 0) / 1000, 'Seconds it must last before it comes on', (text) => setAlert(d, i, j, 'forS', text), { min: 0, max: MAX_ALERT_FOR_S, allowed: `0 to ${MAX_ALERT_FOR_S} seconds` }),
              h('span', { class: 'muted' }, 's')),
            h('div', { class: 'row' }, h('span', { class: 'small muted' }, 'Then stays at least'),
              number((a.keepMs || 0) / 1000, 'Seconds it stays at least', (text) => setAlert(d, i, j, 'keepS', text), { min: 0, max: MAX_ALERT_SHOW_S, allowed: `0 to ${(a.showMs || MAX_ALERT_SHOW_S * 1000) / 1000} seconds` }),
              h('span', { class: 'muted' }, 's')),
            h('div', { class: 'row' }, style),
            h('div', { class: 'row' }, textInput),
            switchRow('Show as long as it lasts', !a.showMs, (on) => {
              setAlert(d, i, j, 'showS', on ? null : Math.max(ALERT_SHOW_S, (a.keepMs || 0) / 1000));
              edited();
              draw();
            }),
            a.showMs ? h('div', { class: 'row' }, h('span', { class: 'small muted' }, 'At most'),
              number(a.showMs / 1000, 'Seconds it shows at most', (text) => setAlert(d, i, j, 'showS', text), { min: 1, max: MAX_ALERT_SHOW_S, allowed: `${Math.max(1, (a.keepMs || 0) / 1000)} to ${MAX_ALERT_SHOW_S} seconds` }),
              h('span', { class: 'muted' }, 's')) : null,
            switchRow('Show on other pages too', a.otherPages !== false, (on) => { setAlert(d, i, j, 'otherPages', on); edited(); },
              'On a page without this value: in a strip at the bottom of the screen.'),
            h('div', { class: 'row' }, color, h('span', { class: 'grow small muted' }, 'Colour'),
              h('button', { class: 'small danger', 'aria-label': 'Remove this alert', onclick: () => { removeAlert(d, i, j); edited(); draw(); } }, 'Remove')));
        }),
        list.length < MAX_ALERTS ? h('div', { class: 'row' }, h('button', { class: 'small', onclick: () => { addAlert(d, i); edited(); draw(); } }, '+ Add alert')) : null,
        list.length ? h('p', { class: 'small muted' }, '"Comes on after" waits until the value has been too high or too low for that long; 0 is at once. "Then stays at least" keeps the alert on that long, also when the value is back sooner; without it an alert stays for one second, so it does not flicker. A value that does not come in cannot be too high or too low; "Alarm when a signal is lost", below the values, warns you of that. "Only if" keeps an alert quiet when it means nothing, such as a low oil pressure before the engine runs (only if RPM is above 500). Alerts of one value work together: one can let the screen flash while another colours the number. Of two that colour the same thing, the last one counts. A click on the knob, a double tap on the screen or the middle button on the Live tab gives the screen its own background back until the alert is over. The text replaces the label while the alert is on.') : null,
        v && v.enabled === false && list.length ? h('p', { class: 'small', style: { color: 'var(--warn)' } }, 'This value is off, so its alerts are off too.') : null);
    };
    draw();
    return box;
  }

  return { el, render };
}
