// What the shift lights do while the engine is cold (display.json "coldEngine"): a lower RPM, all of
// them in one colour. Only the picture changes: nothing is sent to the ECU, and its limiter stays as
// it is. The same rules as lib/dashcore/cold_engine: test/fixtures/shift_lights.json has examples.
// A temperature is in its value's own unit here, as everywhere in display.json.

import { channelById } from '../profile/channels.js';
import { HEX } from './color.js';
import { differencesOf, fromCan, isKey, ownEntry, unitChannel } from './own_values.js';
import { RPM_MAX, RPM_MIN, normalizeShiftLight } from './shift_light.js';

export const COLD_DEFAULTS = { enabled: false, key: 'oil_temp', below: 70, rpm: 4000, color: '#378ADD' };
export const COLD_MARGIN = 5;        // so much under the limit it is cold again
export const COLD_SETTLE_MS = 1000;  // and either only once it has been so for this long
const MOST_BELOW = 1000;

// As the firmware reads it, with everything filled in. A value or a limit that cannot be used turns it off.
export function normalizeColdEngine(v) {
  const o = v && typeof v === 'object' ? v : {};
  const asked = typeof o.key === 'string' ? o.key : COLD_DEFAULTS.key;
  const key = isKey(asked) ? asked : '';
  const known = !Number.isFinite(o.below) || Math.abs(o.below) <= MOST_BELOW;
  const enabled = typeof o.enabled === 'number' ? o.enabled !== 0 : o.enabled === true;
  return {
    enabled: enabled && known && key !== '',
    key,
    below: known && Number.isFinite(o.below) ? o.below : COLD_DEFAULTS.below,
    rpm: Number.isFinite(o.rpm) ? Math.round(Math.max(RPM_MIN, Math.min(RPM_MAX, o.rpm))) : COLD_DEFAULTS.rpm,
    color: HEX.test(o.color || '') ? o.color.toUpperCase() : COLD_DEFAULTS.color,
  };
}

// And as it writes it; undefined when it is as it always was.
export function storedColdEngine(v) {
  const n = normalizeColdEngine(v);
  return Object.keys(n).some((k) => n[k] !== COLD_DEFAULTS[k]) ? n : undefined;
}

// The shift lights as they are while the engine is cold: where and how they look as always, but on
// also when they are off otherwise, and never later than they come then.
export function coldShiftLight(usual, cold) {
  const u = normalizeShiftLight(usual);
  const { rpm } = normalizeColdEngine(cold);
  return { ...u, enabled: true, rpm: u.enabled ? Math.min(u.rpm, rpm) : rpm };
}

// Whether the engine is cold now. `update(temperature, ms)`: null while there is none, and then the
// lights work as usual; what it was is remembered for when it comes back.
export class ColdEngine {
  constructor(cfg) {
    this.cfg = normalizeColdEngine(cfg);
    this.known = false;
    this.wasCold = false;
    this.present = false;
    this.since = null;
  }

  get cold() { return this.present && this.wasCold; }

  update(temperature, ms) {
    this.present = this.cfg.enabled && Number.isFinite(temperature);
    if (!this.present) {
      this.since = null;
      return this.cold;
    }
    const now = temperature < (this.known && !this.wasCold ? this.cfg.below - COLD_MARGIN : this.cfg.below);
    if (now === this.wasCold || !this.known) {
      this.wasCold = now;
      this.known = true;
      this.since = null;
      return this.cold;
    }
    this.since ??= ms;
    if (ms - this.since >= COLD_SETTLE_MS) {
      this.wasCold = now;
      this.since = null;
    }
    return this.cold;
  }
}

// What the design Limit shows while the engine is cold ({ rpm, line }), for a preview: with a temperature
// that is a good deal under the limit. `label`, `unit` and `shown(n)`: how that temperature is shown.
export function coldSample(cfg, { label, unit, shown }) {
  const cold = normalizeColdEngine(cfg.coldEngine);
  return { rpm: coldShiftLight(cfg.shiftLight, cold).rpm, line: `${label} ${Math.round(shown(cold.below - 22))}${unit ? ` ${unit}` : ''}` };
}

const isDegrees = (unit) => /^°|^(deg ?)?[CF]$/i.test(unit || '');

// The values that can say how warm the engine is: the temperatures of the profile, of the value list,
// and differences of two. [{ key, label, available }], those with data first.
export function temperatureChoices(cfg, catalog) {
  const keys = [...new Set([
    COLD_DEFAULTS.key, ...(catalog?.values || []).map((v) => v.key), ...(cfg.values || []).map((v) => v.key),
    ...differencesOf(cfg).map((d) => `diff${d.id}`),
  ])];
  const out = [];
  for (const key of keys) {
    const entry = fromCan(key) ? catalog?.values?.find((v) => v.key === key) : ownEntry(key, cfg, catalog);
    const channel = unitChannel(key, cfg);
    if (channel ? channel.quantity !== 'temperature' : !isDegrees(entry?.unit)) continue;
    out.push({ key, label: entry?.label || channelById(key)?.label || key, available: !!entry?.available });
  }
  return [...out.filter((c) => c.available), ...out.filter((c) => !c.available)];
}
