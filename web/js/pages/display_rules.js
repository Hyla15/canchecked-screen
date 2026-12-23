// Pages that switch by themselves, on the Display tab: while a value is above or below a limit, the page
// of that rule is shown (model/page_rules.js; the dashboard decides).

import { conditionValues, valueDisplay } from '../model/screen.js';
import {
  LEAST_ON_PAGE_MS, MAX_PAGE_RULES, MAX_RULE_FOR_MS, addPageRule, defaultLimit, pageRulesOf, ruleMargin, ruleScale, ruleText, setPageRules,
} from '../model/page_rules.js';
import { shownUnit } from '../model/shown_unit.js';
import { ownNumber, shownNumber } from '../profile/units.js';
import { field, h, replace } from '../ui.js';

export function createRulesCard({ st, changed }) {
  const el = h('details', { class: 'card' });

  const edited = () => changed({ pages: true, editor: false, rules: true });
  function change(i, next) {
    const d = st.draft;
    setPageRules(d, pageRulesOf(d).map((r, k) => {
      if (k !== i) return r;
      const { forMs, ...rule } = { ...r, ...next };
      return forMs ? { ...rule, forMs } : rule;
    }));
    edited();
  }

  function render() {
    const d = st.draft;
    const rules = pageRulesOf(d);
    const few = d.pages.length < 2;
    replace(el,
      h('summary', null, `Pages that switch by themselves${rules.length ? ` (${rules.length})` : ''}`),
      h('div', { class: 'stack' },
        h('p', { class: 'small muted' }, `While a value is above or below a limit, the screen shows the page of that rule; after it, the page that was there comes back. Do more rules apply at once, then the first one in the list counts. A page stays for at least ${LEAST_ON_PAGE_MS / 1000} seconds.`),
        h('p', { class: 'small muted' }, 'Changing the page yourself always wins, with a swipe, the knob or this page: the rule that was on waits until it has been over. Alerts work on every page.'),
        rules.length ? h('div', { class: 'list' }, rules.map((r, i) => ruleItem(r, i, rules.length))) : null,
        few ? h('p', { class: 'small muted' }, 'Add a second page first: there is nothing to switch to.') : null,
        h('div', { class: 'row' }, h('button', {
          disabled: few || rules.length >= MAX_PAGE_RULES,
          onclick: () => { addPageRule(d, st.cat); edited(); },
        }, '+ Add rule'), h('span', { class: 'small muted' }, `${rules.length} of ${MAX_PAGE_RULES}`))));
  }

  function ruleItem(r, i, count) {
    const d = st.draft;
    const n = i + 1;
    const values = conditionValues(d, st.cat);
    const { label, unit: text } = valueDisplay(r.key, d, st.cat);
    const unit = shownUnit(r.key, d);
    const shown = (own) => Number(shownNumber(unit, own).toFixed(2));
    const withUnit = (own) => `${shown(own)}${text ? ` ${text}` : ''}`;
    const known = values.some((v) => v.key === r.key);
    const available = valueDisplay(r.key, d, st.cat).available !== false && known;
    const move = (dir) => {
      const rules = [...pageRulesOf(d)];
      [rules[i], rules[i + dir]] = [rules[i + dir], rules[i]];
      setPageRules(d, rules);
      edited();
    };
    const key = h('select', {
      'aria-label': `Value of rule ${n}`,
      onchange: () => change(i, { key: key.value, limit: defaultLimit(ruleScale(key.value, d, st.cat), r.when) }),
    }, known ? null : h('option', { value: r.key, selected: true }, `${label} (not in this profile)`),
    values.map((v) => h('option', { value: v.key, selected: v.key === r.key }, v.label)));
    const when = h('select', { 'aria-label': `Above or below, rule ${n}`, onchange: () => change(i, { when: when.value }) },
      h('option', { value: 'above', selected: r.when !== 'below' }, 'above'),
      h('option', { value: 'below', selected: r.when === 'below' }, 'below'));
    const limit = h('input', {
      type: 'number', inputMode: 'decimal', step: 'any', value: String(shown(r.limit)), 'aria-label': `Limit of rule ${n}`,
      onchange: () => {
        const v = limit.value === '' ? NaN : ownNumber(unit, Number(limit.value));
        if (Number.isFinite(Math.fround(v))) change(i, { limit: v });
        else limit.value = String(shown(r.limit));
      },
    });
    const secs = h('input', {
      type: 'number', inputMode: 'decimal', min: 0, max: MAX_RULE_FOR_MS / 1000, step: 'any', value: String((r.forMs || 0) / 1000), 'aria-label': `Seconds of rule ${n}`,
      onchange: () => {
        const v = Number(secs.value);
        change(i, { forMs: Number.isFinite(v) ? Math.round(Math.max(0, Math.min(MAX_RULE_FOR_MS, v * 1000))) : 0 });
      },
    });
    const page = h('select', { 'aria-label': `Page of rule ${n}`, onchange: () => change(i, { page: Number(page.value) }) },
      d.pages.map((_, k) => h('option', { value: String(k), selected: k === r.page }, `Page ${k + 1}`)));
    const margin = ruleMargin(r, ruleScale(r.key, d, st.cat));
    const over = withUnit(r.when === 'below' ? r.limit + margin : r.limit - margin);
    return h('div', { class: 'item', 'data-keep': `rule-${i}` },
      h('div', { class: 'row' },
        h('div', { class: 'title grow' }, `${n}. ${ruleText(r, label, withUnit)}`),
        h('button', { class: 'icon small', 'aria-label': `Move rule ${n} up`, disabled: i === 0, onclick: () => move(-1) }, '↑'),
        h('button', { class: 'icon small', 'aria-label': `Move rule ${n} down`, disabled: i === count - 1, onclick: () => move(1) }, '↓')),
      field('Value', key),
      h('div', { class: 'grid2' }, field('Is', when), field(`Limit${text ? ` (${text})` : ''}`, limit)),
      h('div', { class: 'grid2' }, field('For at least (seconds)', secs), field('Shows', page)),
      h('p', { class: 'small muted' }, margin > 0 ? `Over again ${r.when === 'below' ? 'above' : 'under'} ${over}, so the page does not switch to and fro.` : 'This limit is at the end of the scale, so there is no room around it.'),
      available ? null : h('p', { class: 'small warn-text' }, `The active profile has no ${label}: this rule does nothing.`),
      h('button', {
        class: 'small danger', 'aria-label': `Remove rule ${n}`,
        onclick: () => { setPageRules(d, pageRulesOf(d).filter((_, k) => k !== i)); edited(); },
      }, 'Remove'));
  }

  return { el, render };
}
