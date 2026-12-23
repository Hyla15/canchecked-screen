// The correction map: which cell a reading belongs to, when it counts, and what the cells say, by the
// same rules as lib/dashcore/src/dashcore/correction_map.h. The dashboard collects its map itself; this
// makes one from a log, and knows the settings of a map ("map" in docs/profile-schema.md).
// test/fixtures/correction_map.json has examples that both sides are tested with.

export const MAP_POINTS = { min: 4, max: 16 };
export const TRIM_FORMS = ['off', 'percent0', 'percent100', 'factor'];
export const MAP_SHOWS = ['factor', 'percent', 'measured'];
export const MAP_NUMBERS = ['auto', 'on', 'off'];
export const MAP_CELLS = [2, 4, 6, 8, 10, 12, 14, 16];
export const MAP_SPAN = { min: 1, max: 50 };
export const MOST_STAY_MS = 5000;
export const STOICH_PETROL = 14.7;
export const MAX_MAPS = 4;  // that are different, on all pages together

const EVERY_MS = 100;       // a reading in each
const MOST_GAP_MS = 1500;   // after a longer one, staying in a cell starts again
const MOST_CORRECTION = 4;  // the two are not the same kind of number then

/** The points to start with: for the RPM, the throttle and the MAP those of a usual table. */
export function defaultPoints(key) {
  if (key === 'tps') return [0, 2, 4, 6, 8, 10, 15, 20, 25, 30, 40, 50, 60, 70, 85, 100];
  const [from, step] = key === 'rpm' ? [500, 500] : (key === 'map' ? [20, 10] : [0, 5]);
  return Array.from({ length: MAP_POINTS.max }, (_, i) => from + step * i);
}

/** 4 to 16 numbers, each higher than the one before. */
export function validPoints(points) {
  return Array.isArray(points) && points.length >= MAP_POINTS.min && points.length <= MAP_POINTS.max &&
    points.every((p, i) => Number.isFinite(p) && Math.abs(p) <= 1e6 && (i === 0 || Math.fround(p) > Math.fround(points[i - 1])));
}

/** `count` points from the first to the last, as far apart as round numbers allow. */
export function evenPoints(from, to, count) {
  const step = (to - from) / (count - 1);
  // Enough decimals to keep them apart evenly, but no more than that: 0, 6.7, 13.3 and not 6.6667.
  const decimals = Math.max(0, Math.min(3, 1 - Math.floor(Math.log10(Math.abs(step) || 1))));
  const out = Array.from({ length: count }, (_, i) => Number((from + step * i).toFixed(decimals)));
  out[count - 1] = to;
  return out;
}

const number = (v) => (typeof v === 'number' && Number.isFinite(v) ? v : undefined);
const text = (v, otherwise = '') => (typeof v === 'string' ? v : otherwise);
const flag = (v, otherwise) => (typeof v === 'boolean' ? v : otherwise);
const oneOf = (list, v, otherwise) => (list.includes(v) ? v : otherwise);
const within = (v, lo, hi) => Math.max(lo, Math.min(hi, v));

function axisOf(a, key) {
  const k = text(a?.key, key);
  return { key: k, points: validPoints(a?.points) ? [...a.points] : defaultPoints(k) };
}

/** The settings of a map as the firmware reads them; without the place of the item. */
export function mapOptions(it) {
  const out = {
    across: axisOf(it.across, 'rpm'), up: axisOf(it.up, 'tps'),
    measured: text(it.measured, 'afr'), target: text(it.target, 'afr_target'),
    trimForm: oneOf(TRIM_FORMS, it.trimForm, 'off'),
    stayMs: Math.round(within(number(it.stayMs) ?? 500, 0, MOST_STAY_MS)),
    warm: flag(it.warm, true), warmKey: text(it.warmKey, 'clt'), warmFrom: number(it.warmFrom) ?? 70,
    shows: oneOf(MAP_SHOWS, it.shows, 'factor'),
    cells: Math.round(within((number(it.cells) ?? 6) / 2, 1, 8)) * 2,
    numbers: oneOf(MAP_NUMBERS, it.numbers, 'auto'),
    bigNumber: flag(it.bigNumber, true),
    span: within(number(it.span) ?? 10, MAP_SPAN.min, MAP_SPAN.max),
    wide: flag(it.wide, false),
  };
  if (text(it.trim)) out.trim = it.trim;
  if (number(it.targetAt) > 0) out.targetAt = it.targetAt;
  if (number(it.goodAt) > 0) out.goodAt = it.goodAt;
  for (const k of ['low', 'high']) if (number(it[k]) !== undefined) out[k] = it[k];
  if (out.low >= out.high) { delete out.low; delete out.high; }
  return out;
}

export const NEW_MAP = mapOptions({});

// Up to three decimals, and none that say nothing, of the number as the firmware keeps it.
function shortNumber(v) {
  const s = Math.fround(v).toFixed(3).replace(/\.?0+$/, '');
  return s === '-0' ? '0' : s;
}

export const usesTrim = (o) => o.trimForm !== 'off' && !!o.trim;

/** What a map measures as a text: another text is another map, with readings of its own. */
export function mapKey(o) {
  const axis = (a) => `${a.key}@${a.points.map(shortNumber).join(',')}`;
  return [axis(o.across), axis(o.up), o.measured, Number.isFinite(o.targetAt) ? `=${shortNumber(o.targetAt)}` : o.target,
    usesTrim(o) ? `${o.trimForm}:${o.trim}` : ''].join('|');
}

/** Every value that a map looks at. */
export function mapKeys(o) {
  return [o.across.key, o.up.key, o.measured, Number.isFinite(o.targetAt) ? '' : o.target, usesTrim(o) ? o.trim : '', o.warm ? o.warmKey : '']
    .filter((k, i, all) => k && all.indexOf(k) === i);
}

/** How a mixture is written, by its unit: 'afr', 'lambda', or '' when that says nothing. */
export function mixtureUnit(unit, key = '') {
  if (key === 'afr' || key === 'afr_target') return 'afr';
  if (key === 'lambda' || key === 'lambda_target') return 'lambda';
  const u = String(unit || '').trim().toLowerCase();
  if (['λ', 'lambda', 'lam', 'l'].includes(u)) return 'lambda';
  return ['afr', ':1', 'afr:1'].includes(u) ? 'afr' : '';
}

/** What a reading must lie between. */
export function mapRange(o, measuredUnit) {
  const [low, high] = measuredUnit === 'lambda' ? [0.68, 1.22] : [10, 18];
  return { low: o.low ?? low, high: o.high ?? high };
}

/**
 * Where a value is along the points: 0 at the first, 1.5 halfway the second and the third, never past the
 * ends. `within`: no further past one of them than the cell there reaches. Null for a value that is not there.
 */
export function pointPlace(points, value) {
  const v = Math.fround(value);
  if (value === null || !Number.isFinite(v)) return null;
  const p = points.map(Math.fround);
  const n = p.length;
  const inside = v >= p[0] - (p[1] - p[0]) / 2 && v <= p[n - 1] + (p[n - 1] - p[n - 2]) / 2;
  if (v <= p[0]) return { at: 0, within: inside };
  if (v >= p[n - 1]) return { at: n - 1, within: inside };
  let i = 1;
  while (v >= p[i]) ++i;
  return { at: i - 1 + (v - p[i - 1]) / (p[i] - p[i - 1]), within: true };
}
export const placeCell = (place) => Math.floor(place + 0.5);

// As llround(): halves away from 0.
const round = (v) => Math.sign(v) * Math.round(Math.abs(v));

/**
 * A map that collects: `step(now, ms)` with { across, up, measured, target, trim, warm }, each a number in its
 * own unit or null when it is not there. `units`: { measured, target } as mixtureUnit() gives them.
 */
export function correctionMap(o, units = {}) {
  const columns = o.across.points.length;
  const cells = Array.from({ length: columns * o.up.points.length }, () => ({ count: 0, sum: 0, corrected: 0, correction: 0 }));
  const range = mapRange(o, units.measured);
  const [low, high] = [Math.fround(range.low), Math.fround(range.high)];
  let at = -1;
  let since = 0;
  let last = -Infinity;
  let next = null;
  let odd = false;

  function correctionOf(now) {
    let target = Math.fround((o.target && now.target) || NaN);
    if (Number.isFinite(o.targetAt)) target = Math.fround(o.targetAt);
    else if (units.measured === 'afr' && units.target === 'lambda') target *= STOICH_PETROL;
    else if (units.measured === 'lambda' && units.target === 'afr') target /= STOICH_PETROL;
    if (!(target > 0)) return NaN;
    let trim = 1;
    if (usesTrim(o)) {
      const t = Math.fround(now.trim ?? NaN);
      trim = o.trimForm === 'percent0' ? 1 + t / 100 : (o.trimForm === 'percent100' ? t / 100 : t);
    }
    return Math.fround(now.measured) / target * trim;
  }

  function step(now, ms) {
    const x = pointPlace(o.across.points, now.across);
    const y = pointPlace(o.up.points, now.up);
    const here = x?.within && y?.within ? placeCell(y.at) * columns + placeCell(x.at) : -1;
    if (here !== at || ms - last > MOST_GAP_MS) {
      at = here;
      since = ms;
      next = null;
    }
    last = ms;
    if (at < 0 || ms - since < o.stayMs) return false;
    next ??= ms;
    if (ms < next) return false;
    const measured = Math.fround(now.measured ?? NaN);
    if (!(measured > low && measured < high)) return false;
    if (o.warm && now.warm !== null && now.warm < o.warmFrom) return false;  // not known: it does not stop anything
    next += EVERY_MS;
    if (ms >= next) next = ms + EVERY_MS;
    const c = cells[at];
    ++c.count;
    c.sum += round(measured * 1000);
    const correction = correctionOf(now);
    if (Number.isFinite(correction)) {
      odd = correction > MOST_CORRECTION || correction < 1 / MOST_CORRECTION;
      if (!odd) {
        ++c.corrected;
        c.correction += round(correction * 10000);
      }
    }
    return true;
  }
  return { columns, rows: o.up.points.length, cells, step, get oddCorrection() { return odd; } };
}

/** The correction of a cell as a factor, and what was measured, on average; null without readings. */
export const cellFactor = (c) => (c.corrected ? c.correction / c.corrected / 10000 : null);
export const cellMeasured = (c) => (c.count ? c.sum / c.count / 1000 : null);

// With so many decimals, and a half up, as the firmware.
const rounded = (v, decimals) => (Math.floor(v * 10 ** decimals + 0.5) / 10 ** decimals).toFixed(decimals);

/** The number of a cell; "--" without one. A percentage has no sign behind it. */
export function cellText(c, shows, decimals) {
  const v = shows === 'measured' ? cellMeasured(c) : cellFactor(c);
  if (v === null) return '--';
  if (shows === 'measured') return rounded(v, decimals);
  if (shows === 'factor') return rounded(v, 2);
  const percent = round((v - 1) * 100) + 0;
  return percent > 0 ? `+${percent}` : `${percent}`;
}

/** Which cells the screen shows of `points`: a window of `cells` that moves along with the dot. */
export function mapWindow(points, cells) {
  const size = Math.min(points, cells);
  const edge = size >= 6 ? 1 : 0;
  let from = 0;
  return {
    size,
    get from() { return from; },
    follow(cell) {
      if (cell < 0) return false;
      let to = from;
      if (cell < from + edge) to = cell - edge;
      else if (cell > from + size - 1 - edge) to = cell - (size - 1 - edge);
      to = Math.max(0, Math.min(points - size, to));
      const moved = to !== from;
      from = to;
      return moved;
    },
  };
}
