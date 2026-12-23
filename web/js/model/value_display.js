// What a value is called and shown in: all that the Live tab needs of screen.js, which has the rest of the screen's
// configuration and is loaded with the tabs that edit it.

import { shownDecimals } from '../profile/units.js';
import { ownEntry, unitChannel } from './own_values.js';
import { shownUnit } from './shown_unit.js';

// A value's key as { kind, ... }: that of a channel, or of a signal of the DBC (signalKey() in screen.js).
export function parseKey(key) {
  const m = /^(x?)(\d+):(.+)$/.exec(key || '');
  if (!m) return { kind: 'channel', id: key };
  return { kind: 'signal', ext: m[1] === 'x', msg: Number(m[2]), name: m[3] };
}

// Label, unit and decimals of a value: the dashboard's defaults (catalog or channel list)
// with the chosen unit and the overrides from the value list. `available`: the profile can decode it. `off`: it is
// switched off in the value list, so no page shows it.
export function valueDisplay(key, cfg, catalog) {
  const entry = ownEntry(key, cfg, catalog) || catalog?.values?.find((v) => v.key === key);
  const channel = catalog?.channels?.find((c) => c.id === key);
  const parsed = parseKey(key);
  const base = entry || channel || {
    label: parsed.kind === 'signal' ? parsed.name : key, unit: '', decimals: 0,
  };
  const ov = cfg?.values?.find((v) => v.key === key) || {};
  const chosen = shownUnit(key, cfg);
  const unit = chosen ? chosen.text : (base.unit || '');
  const decimals = chosen ? shownDecimals(unitChannel(key, cfg).id, chosen) : (base.decimals ?? 0);
  return {
    label: ov.label || base.label || key,
    unit: ov.unit !== undefined ? ov.unit : unit,
    decimals: Number.isFinite(ov.decimals) ? ov.decimals : decimals,
    available: entry ? entry.available : (channel ? !!channel.mapped : false),
    off: ov.enabled === false,
    peak: ov.peak || '',
  };
}
