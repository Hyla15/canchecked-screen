// The Display tab's "Units" card: what temperatures, pressures and the speed are shown in, for
// the whole dashboard. One value can differ (the "Unit" of a value, display_values.js).

import { UNIT_KINDS, setUnitForAll, unitForAll } from '../model/shown_unit.js';
import { field, h, replace } from '../ui.js';

export function createUnitsCard({ st, changed }) {
  const el = h('details', { class: 'card' });

  function render() {
    const d = st.draft;
    const choice = (kind) => {
      const now = unitForAll(d, kind);
      const sel = h('select', {
        onchange: () => { setUnitForAll(d, kind, sel.value); changed({ values: true, units: true, look: true }); },
      }, kind.units.map((u) => h('option', { value: u.id, selected: u === now }, u.text)));
      return h('div', { 'data-keep': `units-${kind.id}` }, field(kind.label, sel));
    };
    replace(el,
      h('summary', null, `Units: ${UNIT_KINDS.map((k) => unitForAll(d, k).text).join(', ')}`),
      h('div', { class: 'stack' },
        h('p', { class: 'small muted' }, 'What the screen and this page show. One value can have another unit: open it under Values and alerts. An alert goes off at the same moment in any unit.'),
        h('div', { class: 'grid2' }, UNIT_KINDS.map(choice))));
  }

  return { el, render };
}
