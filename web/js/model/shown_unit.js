// The unit a person chose for a value: for that value alone (display.json "showIn"), or for the
// whole dashboard ("units"). As the dashboard does it (lib/dashcore layout.cpp displayFor()).
//
// Everything in display.json, the limits of alerts included, and every reading stays in the
// channel's own unit; shownNumber() and ownNumber() (profile/units.js) go between what is
// stored and what a person sees and types.

import { SHOWN_UNITS } from '../profile/units.js';
import { isDifference, unitChannel } from './own_values.js';

// The kinds of values with a choice, as display.json "units" names them. The first unit of each
// is the dashboard's own.
export const UNIT_KINDS = [
  { id: 'temperature', label: 'Temperature', quantity: 'temperature' },
  { id: 'pressure', label: 'Pressure', quantity: 'pressure' },
  { id: 'speed', label: 'Speed', quantity: 'vehicleSpeed' },
].map((k) => ({ ...k, units: SHOWN_UNITS.filter((u) => u.quantity === k.quantity) }));

// The kind of the value `key`; undefined for one without a choice (rpm, volts, a signal of the DBC).
// A difference has that of its A.
export function unitKind(key, cfg) {
  const channel = unitChannel(key, cfg);
  return channel ? UNIT_KINDS.find((k) => k.quantity === channel.quantity) : undefined;
}

// The unit chosen for the whole dashboard, or its own.
export function unitForAll(cfg, kind) {
  return kind.units.find((u) => u.id === cfg?.units?.[kind.id]) || kind.units[0];
}

// What `key` is shown in, one of SHOWN_UNITS; null: nothing to convert. That is also so for a
// value with a text of its own as the unit: the profile may have converted it already. For a
// difference without the offset: 10 °C more is 18 °F more, not 50.
export function shownUnit(key, cfg) {
  const kind = unitKind(key, cfg);
  const v = cfg?.values?.find((x) => x.key === key);
  if (!kind || (v && v.unit)) return null;
  const unit = kind.units.find((u) => u.id === v?.showIn) || unitForAll(cfg, kind);
  if (unit === kind.units[0]) return null;
  return isDifference(key) ? { ...unit, offset: 0 } : unit;
}

// Chooses a unit for the whole dashboard.
export function setUnitForAll(cfg, kind, id) {
  const units = { ...cfg.units };
  if (id === kind.units[0].id) delete units[kind.id];
  else units[kind.id] = id;
  if (Object.keys(units).length) cfg.units = units;
  else delete cfg.units;
}

// And for the value `index` alone; '': as the whole dashboard. Takes a typed text away.
export function setUnitOf(cfg, index, id) {
  const v = cfg.values[index];
  if (!v) return;
  delete v.unit;
  if (id) v.showIn = id;
  else delete v.showIn;
}
