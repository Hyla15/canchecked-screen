// Logs: what the dashboard keeps of what it measured. The correction maps (maps_card.js).

import { api } from '../api.js';
import { replace } from '../ui.js';
import { createMapsCard } from './maps_card.js';

export async function mount(view, { live, catalog, toast, navigate }) {
  const mapsCard = createMapsCard({ toast, navigate });
  replace(view, mapsCard.el);
  let gen = null;

  async function load(pg) {
    const [screen, cat] = await Promise.all([api('GET', '/api/screen'), catalog.get(pg !== undefined)]);
    gen = screen.gen;
    mapsCard.setScreen(screen.config, cat);
  }
  await load();
  await mapsCard.refresh();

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
    off();
    mapsCard.leave();
  };
}
