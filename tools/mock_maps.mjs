// The correction maps of the mock server, as src/app/maps.cpp keeps them on the dashboard: one for each
// different map on the pages, with what a drive of a quarter of an hour gave when it is new. Then it goes on
// with what is on the bus, and clearing it makes it start with nothing.

import { correctionMap, mapKey, mixtureUnit } from '../web/js/model/correction_map.js';
import { differentMaps, mapNames } from '../web/js/model/map_items.js';

// As dash::mapId: a CRC-32 of the key.
export function mapId(key) {
  let crc = 0xffffffff;
  for (const byte of Buffer.from(key)) {
    crc ^= byte;
    for (let i = 0; i < 8; i++) crc = (crc >>> 1) ^ (crc & 1 ? 0xedb88320 : 0);
  }
  return ((crc ^ 0xffffffff) >>> 0).toString(16).padStart(8, '0');
}

const DRIVE_MS = 15 * 60 * 1000;

// What a map looks at, from a function that gives a value or null.
const looks = (o, value) => ({
  across: value(o.across.key), up: value(o.up.key), measured: value(o.measured), target: value(o.target),
  trim: value(o.trim), warm: value(o.warmKey),
});

// A drive: the throttle and the RPM go their own ways, and the mixture is off by a bit that belongs to the place.
export function driveValues(ms, usual) {
  const s = ms / 1000;
  const wave = (period, shift) => 0.5 + 0.5 * Math.sin((2 * Math.PI * s) / period + shift);
  const load = wave(47, 0) * wave(131, 1);
  const rpm = 900 + 6300 * (0.35 * load + 0.65 * wave(83, 2));
  const tps = 100 * load ** 1.4;
  const off = 1 + 0.07 * Math.sin(rpm / 1100) * Math.cos(tps / 24) + 0.01 * wave(3, 0);
  const target = tps > 60 ? 12.6 : 14.7;
  const known = {
    rpm, tps, map: 25 + 75 * load, clt: 88, oil_temp: 92, afr: target * off, afr_target: target, lambda: (target * off) / 14.7, lambda_target: target / 14.7,
  };
  return (key) => known[key] ?? usual(key);
}

export class MockMaps {
  #maps = new Map();  // id -> { key, it, map, units, live }

  /** `screen()`: display.json; `entryOf(key)`: { unit, available } of a value; `now()`: the values on the bus as { key: value }. */
  constructor(screen, entryOf, now) {
    Object.assign(this, { screen, entryOf, now });
  }

  // The maps of the pages as they are now. One that goes keeps its cells, for when it comes back.
  #follow() {
    for (const m of this.#maps.values()) m.live = false;
    for (const { key, it } of differentMaps(this.screen())) {
      const id = mapId(key);
      const known = this.#maps.get(id);
      if (known) {
        Object.assign(known, { live: true, it });
        continue;
      }
      const m = this.#start(key, it);
      this.#maps.set(id, m);
      if (mapNames(it).slice(0, 3).some((k) => !this.entryOf(k)?.available)) continue;
      // Looked up once: the whole drive goes in one answer, which has to be there before the page gives up.
      const now = this.now();
      const there = new Set(Object.values(looks(it, (k) => k)).filter((k) => k && this.entryOf(k)?.available));
      for (let ms = 0; ms < DRIVE_MS; ms += 100) {
        const value = driveValues(ms, (k) => now[k] ?? null);
        m.map.step(looks(it, (k) => (there.has(k) ? value(k) : null)), ms);
      }
    }
  }

  #start(key, it) {
    const units = Object.fromEntries(['measured', 'target'].map((k) => [k, it[k] ? mixtureUnit(this.entryOf(it[k])?.unit, it[k]) : '']));
    return { key, it, units, live: true, map: correctionMap(it, units) };
  }

  /** With the values on the bus, about ten times a second; not with those of the demo. */
  step(ms) {
    this.#follow();
    const live = [...this.#maps.values()].filter((m) => m.live);
    if (!live.length) return;
    const now = this.now();
    for (const m of live) m.map.step(looks(m.it, (k) => now[k] ?? null), ms + DRIVE_MS);
  }

  list() {
    this.#follow();
    return [...this.#maps].map(([id, m]) => (!m.live ? { id, live: false } : {
      id, live: true, key: mapKey(m.it), loaded: true, measuredUnit: m.units.measured, targetUnit: m.units.target, odd: m.map.oddCorrection,
      cells: m.map.cells.flatMap((c, i) => (c.count ? [[i, c.count, c.sum, c.corrected, c.correction]] : [])),
    }));
  }

  /** False when there is no such map. */
  clear(id) {
    this.#follow();
    const m = this.#maps.get(id);
    if (!m) return false;
    if (m.live) this.#maps.set(id, this.#start(m.key, m.it));
    else this.#maps.delete(id);
    return true;
  }
}
