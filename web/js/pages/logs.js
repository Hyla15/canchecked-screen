// Logs: what the dashboard keeps of what it measured. The logs (logs_card.js) and one of them as a graph (log_view.js), what is
// logged (log_settings_card.js), and the correction maps (maps_card.js).

import { api } from '../api.js';
import { asLogged } from '../model/log_use.js';
import { shownUnit, unitKind } from '../model/shown_unit.js';
import { shownDecimals, shownNumber } from '../profile/units.js';
import { unitChannel } from '../model/own_values.js';
import { replace } from '../ui.js';
import { createLogSettingsCard } from './log_settings_card.js';
import { createLogView } from './log_view.js';
import { createLogsCard, saveLogAs } from './logs_card.js';
import { createMapsCard } from './maps_card.js';

const LOG_HASH = '#/logs?log';

export async function mount(view, { live, catalog, toast, navigate }) {
  let gen = null;
  let screen = null;
  let shown = null;  // the log that is looked at
  let left = false;  // the tab: what was still being read may not come on the page of another one

  // A value of a log as the page shows that value now: in the unit that was chosen for it. Its name is the one it had.
  function showOf(v) {
    const own = asLogged(v);
    const unit = screen ? shownUnit(v.key, screen) : null;
    // A difference can have been one of something else then: only what is in the unit that it has now is converted.
    if (!unit || v.unit !== unitKind(v.key, screen).units[0].text) return own;
    return { ...own, unit: unit.text, decimals: Math.max(v.decimals, shownDecimals(unitChannel(v.key, screen)?.id, unit)), shown: (x) => shownNumber(unit, x) };
  }

  function open(log, about) {
    if (left) return;
    leaveLog();
    shown = createLogView({
      log, about, showOf, screen, toast, back,
      save: () => saveLogAs({ name: about.name, bytes: () => about.bytes, showOf, toast }),
    });
    replace(view, shown.el);
    shown.measure();
    window.scrollTo?.(0, 0);
    // A step of its own, so the phone's Back goes to the list.
    ownStep = !atLog();
    if (ownStep) location.hash = LOG_HASH;
  }
  let ownStep = false;
  const atLog = () => location.hash === LOG_HASH;
  const moved = () => { if (shown && !atLog()) list(); };
  window.addEventListener('hashchange', moved);
  function leaveLog() {
    shown?.leave();
    shown = null;
  }
  function back() {
    if (ownStep && atLog()) history.back();
    else list();
  }
  function list() {
    leaveLog();
    cards();
    logsCard.refresh();
  }
  const cards = () => replace(view, logsCard.el, settingsCard.el, mapsCard.el);

  const logsCard = createLogsCard({ toast, open, showOf: () => showOf });
  const mapsCard = createMapsCard({ toast, navigate });
  const settingsCard = createLogSettingsCard({ toast, saved: () => load().catch(() => {}) });
  cards();

  async function load(pg) {
    const [now, cat] = await Promise.all([api('GET', '/api/screen'), catalog.get(pg !== undefined)]);
    gen = now.gen;
    screen = now.config;
    logsCard.setScreen(screen);
    settingsCard.setScreen(structuredClone(screen), cat);
    mapsCard.setScreen(screen, cat);
  }
  await load();
  await Promise.all([logsCard.refresh(), mapsCard.refresh()]);

  let busy = false;
  const off = live.on(async (msg) => {
    if (msg.t !== 'live' || msg.gen === gen || busy) return;
    busy = true;
    try {
      await load(msg.pg);  // the pages, the values or the profile changed
      await mapsCard.refresh();
    } catch (e) {
      // with the next message
    } finally {
      busy = false;
    }
  });
  return () => {
    left = true;
    window.removeEventListener('hashchange', moved);
    off();
    leaveLog();
    logsCard.leave();
    mapsCard.leave();
  };
}
