// Units in DBC files: what they measure, and how to convert them to the unit of a logical
// channel (°C, kPa, km/h, V, λ, ...). Every conversion is affine: value × scale + offset.

const STOICH_PETROL = 14.7;
const AIR_KPA = 101.325;  // the outside air at sea level

// Quantity of each unit (keys from unitKey()). A few units mean more than one thing ("L" is
// litre or lambda); the channel being matched decides. `zero`: what a pressure counts from,
// "air" (outside) or "vacuum", when the unit says so.
const UNITS = new Map();
function def(keys, quantity, scale = 1, offset = 0, zero = '') {
  for (const k of keys) {
    const list = UNITS.get(k) || [];
    list.push({ quantity, scale, offset, zero });
    UNITS.set(k, list);
  }
}

def(['c', '°c', 'degc', 'degreec', 'degreesc', 'celsius', 'celcius', 'degcelsius', '℃', 'gradc', '°celsius', 'gradcelsius'], 'temperature');
def(['k', 'kelvin', 'degk', '°k'], 'temperature', 1, -273.15);
def(['f', '°f', 'degf', 'degreef', 'degreesf', 'fahrenheit', 'degfahrenheit', '℉', 'gradf'], 'temperature', 5 / 9, -160 / 9);
for (const [keys, scale] of [
  [['kpa', 'kilopascal'], 1], [['bar'], 100], [['mbar', 'millibar', 'hpa'], 0.1], [['pa'], 0.001], [['mpa'], 1000],
  [['psi', 'lb/in2', 'lbf/in2'], 6.894757293168], [['inhg'], 3.386389], [['mmhg'], 0.1333224], [['kg/cm2', 'kg/cm²', 'kgf/cm2'], 98.0665],
]) {
  def(keys, 'pressure', scale);
  const marked = (marks) => keys.flatMap((k) => marks.flatMap((m) => [k + m, `${k}(${m})`]));
  def(marked(['a', 'abs', 'absolute']), 'pressure', scale, 0, 'vacuum');
  def(marked(['g', 'gauge', 'gage', 'rel', 'relative']), 'pressure', scale, 0, 'air');
}
def(['rpm', '1/min', 'min-1', 'min^-1', 'r/min', 'rev/min', 'revs/min', 'u/min', 'upm', 'tr/min', 'omw/min', 'giri/min'], 'speed');
def(['krpm'], 'speed', 1000);
def(['km/h', 'kmh', 'kph', 'kmph', 'km/hr'], 'vehicleSpeed');
def(['mph', 'mi/h', 'mi/hr', 'miles/h'], 'vehicleSpeed', 1.609344);
def(['m/s'], 'vehicleSpeed', 3.6);
def(['v', 'volt', 'volts', 'vdc', 'voltdc'], 'voltage');
def(['mv', 'millivolt'], 'voltage', 0.001);
def(['%', 'pct', 'percent', '%tps', 'prozent'], 'percent');
def(['deg', '°', 'degree', 'degrees', 'grad', '°btdc', 'degbtdc', 'degreesbtdc', 'dbtdc', 'btdc', '°ca', 'degca', 'degcrank', '°crk',
  'degcrk', '°kw', 'degkw', 'gradkw', '°ckw'], 'angle');
def(['lambda', 'λ', 'lam', 'la', 'l'], 'lambda');
def(['afr', ':1', 'afr:1'], 'afr');
// Units of things no channel shows: a signal with one of these never maps to a channel.
def(['ms', 's', 'sec', 'us', 'µs', 'min', 'h', 'mm', 'cm', 'm', 'km', 'cc', 'cc/min', 'l/h', 'l/min',
  'ml', 'db', 'g', 'm/s2', 'm/s^2', 'deg/s', '°/s', 'km/l', 'l/100km', 'mpg', 'mm/s', 'ppm', 'g/m3',
  'g/s', 'kg/h', 'mg', 'mg/stroke', 'a', 'ma', 'hz', 'khz', 'w', 'kw', 'hp', 'nm', 'lb-ft', 'ohm', 'l',
  'gal', 'kg', 'lbs', 'rad', 'kpa/s', 'bar/s', 'rpm/s', '%/s', '°c/s', 'degc/s'], 'other');

// What people write for "no unit". A number of steps ("counts", "raw") is not one of them: that has to be scaled.
const NONE = new Set(['-', '--', '1', 'none', 'n/a', 'na', 'unitless', 'bit', 'bits']);
// Degrees of what? For a temperature these say too little.
const DEGREES = new Set(['deg', '°', 'degree', 'degrees', 'grad']);

/** Comparable form of a unit: lower case, without spaces ("Deg. C" -> "degc"), brackets around it, and with
 * its degree sign as it was before a program wrote it in the wrong letters ("Â°C", "?C"). */
export function unitKey(unit) {
  const key = String(unit || '').trim().toLowerCase().replace(/[\s_]+/g, '')
    .replace(/^[[(](.*)[\])]$/, '$1').replace(/([a-z])\./g, '$1')
    .replace(/â°|[º˚]/g, '°').replace(/^[?\ufffdø](?=[cfk]$)/, '°');
  return NONE.has(key) ? '' : key;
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
 * Returns { ok, scale, offset, note, zero } where note is '' (unit matches), 'unitless' (no unit
 * in the DBC), 'unknown' (a unit this table does not know, or that says too little) or 'converted'.
 * ok is false when the unit clearly measures something else; `measures` then names that quantity.
 */
export function unitConversion(unit, quantity) {
  const key = unitKey(unit);
  if (!key) return { ok: true, scale: 1, offset: 0, note: 'unitless', zero: '' };
  const entries = unitEntries(key);
  if (!entries || (quantity === 'temperature' && DEGREES.has(key))) return { ok: true, scale: 1, offset: 0, note: 'unknown', zero: '' };
  const same = entries.find((e) => e.quantity === quantity);
  if (same) {
    const identity = same.scale === 1 && same.offset === 0;
    return { ok: true, scale: same.scale, offset: same.offset, note: identity ? '' : 'converted', zero: same.zero };
  }
  if (quantity === 'afr' && entries.some((e) => e.quantity === 'lambda')) {
    return { ok: true, scale: STOICH_PETROL, offset: 0, note: 'converted', zero: '' };
  }
  if (quantity === 'lambda' && entries.some((e) => e.quantity === 'afr')) {
    return { ok: true, scale: 1 / STOICH_PETROL, offset: 0, note: 'converted', zero: '' };
  }
  return { ok: false, scale: 1, offset: 0, note: 'mismatch', zero: '', measures: entries[0].quantity };
}

/** Whether a pressure counts from something else than the channel does (its `zero`): "psig" for the MAP. */
export const otherZero = (conversion, channel) => !!conversion.zero && !!channel.zero && conversion.zero !== channel.zero;

/** Rounds a conversion factor so the stored JSON stays readable (9 significant digits). */
export function tidy(n) {
  return Number(Number(n).toPrecision(9));
}

// The units a person can choose for what they see, as display.json names them; the same list
// as lib/dashcore/src/dashcore/shown_unit.cpp, tested with the same examples
// (test/fixtures/shown_units.json). `scale` and `offset` go to the channel's own unit.
export const SHOWN_UNITS = [
  { id: 'degC', text: '°C', quantity: 'temperature', decimals: 0 },
  { id: 'degF', text: '°F', quantity: 'temperature', decimals: 0 },
  { id: 'kPa', text: 'kPa', quantity: 'pressure', decimals: 0 },
  { id: 'bar', text: 'bar', quantity: 'pressure', decimals: 1 },
  { id: 'psi', text: 'psi', quantity: 'pressure', decimals: 0 },
  { id: 'km/h', text: 'km/h', quantity: 'vehicleSpeed', decimals: 0 },
  { id: 'mph', text: 'mph', quantity: 'vehicleSpeed', decimals: 0 },
].map((u) => {
  const { scale, offset } = unitConversion(u.text, u.quantity);
  return { ...u, scale, offset };
});

/**
 * A number in the channel's own unit as a person sees it in `unit` (null: the same), without the
 * small errors of the float the dashboard keeps: 230 °F is 110 °C, and has to come back as 230.
 */
export function shownNumber(unit, own) {
  if (!unit || !Number.isFinite(own)) return own;
  const v = Number(((own - unit.offset) / unit.scale).toPrecision(6));  // a float has seven digits
  return Number(v.toFixed(4)) + 0;  // 0 °F is -17.78 °C: what is left of it is no number, nor "-0"
}

/** And back: what was typed in `unit`, in the channel's own unit. */
export function ownNumber(unit, shown) {
  return unit && Number.isFinite(shown) ? tidy(shown * unit.scale + unit.offset) : shown;
}

/** How many decimals a channel has in `unit`: for the MAP in bar one more. */
export function shownDecimals(channelId, unit) {
  return unit.decimals + (channelId === 'map' && unit.id === 'bar' ? 1 : 0);
}

/**
 * The `convert` object of a channel mapping (docs/profile-schema.md), or null when the value
 * needs no conversion. A pressure that counts from something else than the channel gets the outside air
 * at sea level added, or taken off.
 */
export function conversionFor(unit, channel) {
  const c = unitConversion(unit, channel.quantity);
  const offset = c.offset + (otherZero(c, channel) ? (channel.zero === 'vacuum' ? AIR_KPA : -AIR_KPA) : 0);
  if (!c.ok || (c.scale === 1 && offset === 0)) return null;
  return { from: String(unit).trim(), to: channel.unit, scale: tidy(c.scale), offset: tidy(offset) };
}
