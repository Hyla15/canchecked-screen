// Units in DBC files: what they measure, and how to convert them to the unit of a logical
// channel (°C, kPa, km/h, V, λ, ...). Every conversion is affine: value × scale + offset.

const STOICH_PETROL = 14.7;

// Quantity of each unit (keys from unitKey()). A few units mean more than one thing ("L" is
// litre or lambda); the channel being matched decides.
const UNITS = new Map();
function def(keys, quantity, scale = 1, offset = 0) {
  for (const k of keys) {
    const list = UNITS.get(k) || [];
    list.push({ quantity, scale, offset });
    UNITS.set(k, list);
  }
}

def(['c', '°c', 'degc', 'degreec', 'degreesc', 'celsius', 'degcelsius', '℃', 'gradc'], 'temperature');
def(['k', 'kelvin', 'degk', '°k'], 'temperature', 1, -273.15);
def(['f', '°f', 'degf', 'degreef', 'degreesf', 'fahrenheit', '℉'], 'temperature', 5 / 9, -160 / 9);
def(['kpa', 'kpaa', 'kpag', 'kpa(a)', 'kpa(g)'], 'pressure');
def(['bar', 'bara', 'barg'], 'pressure', 100);
def(['mbar', 'hpa'], 'pressure', 0.1);
def(['pa'], 'pressure', 0.001);
def(['mpa'], 'pressure', 1000);
def(['psi', 'psia', 'psig'], 'pressure', 6.894757293168);
def(['inhg'], 'pressure', 3.386389);
def(['mmhg'], 'pressure', 0.1333224);
def(['rpm', '1/min', 'min-1', 'min^-1', 'r/min', 'rev/min', 'revs/min', 'u/min'], 'speed');
def(['km/h', 'kmh', 'kph', 'kmph', 'km/hr'], 'vehicleSpeed');
def(['mph'], 'vehicleSpeed', 1.609344);
def(['m/s'], 'vehicleSpeed', 3.6);
def(['v', 'volt', 'volts'], 'voltage');
def(['mv'], 'voltage', 0.001);
def(['%', 'pct', 'percent', '%tps'], 'percent');
def(['deg', '°', 'degree', 'degrees', '°btdc', 'degbtdc', 'btdc', '°ca', 'degca', 'degcrank'], 'angle');
def(['lambda', 'λ', 'lam', 'l'], 'lambda');
def(['afr', ':1', 'afr:1'], 'afr');
// Units of things no channel shows: a signal with one of these never maps to a channel.
def(['ms', 's', 'sec', 'us', 'µs', 'min', 'h', 'mm', 'cm', 'm', 'km', 'cc', 'cc/min', 'l/h', 'l/min',
  'ml', 'db', 'g', 'm/s2', 'm/s^2', 'deg/s', '°/s', 'km/l', 'l/100km', 'mpg', 'mm/s', 'ppm', 'g/m3',
  'g/s', 'kg/h', 'mg', 'mg/stroke', 'a', 'ma', 'hz', 'khz', 'w', 'kw', 'hp', 'nm', 'lb-ft', 'ohm', 'l',
  'gal'], 'other');

/** Comparable form of a unit: lower case, without spaces ("deg C" -> "degc"). */
export function unitKey(unit) {
  return String(unit || '').trim().toLowerCase().replace(/\s+/g, '').replace(/º/g, '°');
}

// The table's entries for a unit key. Some DBCs (MaxxECU) put the quantity in front of the
// unit, "pressure:kPa" or "temperature:C": then the part after the last ":" is the unit.
function unitEntries(key) {
  const entries = UNITS.get(key);
  if (entries || !key.includes(':')) return entries;
  return UNITS.get(key.slice(key.lastIndexOf(':') + 1));
}

/**
 * How a signal with `unit` converts to a channel of `quantity`.
 * Returns { ok, scale, offset, note } where note is '' (unit matches), 'unitless' (no unit
 * in the DBC), 'unknown' (a unit this table does not know) or 'converted'. ok is false when
 * the unit clearly measures something else; `measures` then names that quantity.
 */
export function unitConversion(unit, quantity) {
  const key = unitKey(unit);
  if (!key) return { ok: true, scale: 1, offset: 0, note: 'unitless' };
  const entries = unitEntries(key);
  if (!entries) return { ok: true, scale: 1, offset: 0, note: 'unknown' };
  const same = entries.find((e) => e.quantity === quantity);
  if (same) {
    const identity = same.scale === 1 && same.offset === 0;
    return { ok: true, scale: same.scale, offset: same.offset, note: identity ? '' : 'converted' };
  }
  if (quantity === 'afr' && entries.some((e) => e.quantity === 'lambda')) {
    return { ok: true, scale: STOICH_PETROL, offset: 0, note: 'converted' };
  }
  if (quantity === 'lambda' && entries.some((e) => e.quantity === 'afr')) {
    return { ok: true, scale: 1 / STOICH_PETROL, offset: 0, note: 'converted' };
  }
  return { ok: false, scale: 1, offset: 0, note: 'mismatch', measures: entries[0].quantity };
}

/** Rounds a conversion factor so the stored JSON stays readable (9 significant digits). */
export function tidy(n) {
  return Number(Number(n).toPrecision(9));
}

/**
 * The `convert` object of a channel mapping (docs/profile-schema.md), or null when the value
 * needs no conversion.
 */
export function conversionFor(unit, channel) {
  const c = unitConversion(unit, channel.quantity);
  if (!c.ok || (c.scale === 1 && c.offset === 0)) return null;
  return { from: String(unit).trim(), to: channel.unit, scale: tidy(c.scale), offset: tidy(c.offset) };
}

/** "K → °C" style text for a conversion, or ''. */
export function conversionText(convert) {
  if (!convert) return '';
  const from = convert.from || '?';
  const to = convert.to || 'channel unit';
  return `${from} → ${to}`;
}
