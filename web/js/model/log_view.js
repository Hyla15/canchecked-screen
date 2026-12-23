// How a log (model/log_file.js) shows as a graph: which part of it, the line of each value and the times below it. Also how
// a log is called. Pure functions; the page is pages/log_view.js.

export const LEAST_VIEW_MS = 1000;
export const MOST_LINES = 8;  // at once: as many as there are colours that can be told apart

// A pause of the ECU, or a gap, is no straight line from before to after.
const breakMs = (log) => Math.max(3 * log.everyMs, 1000);

const pad = (n) => String(n).padStart(2, '0');

/** A time in a log, from its start: "1:05", "1:02:03", and with tenths "1:05.3". */
export function clockText(ms, tenths = false) {
  const t = Math.max(0, tenths ? Math.round(ms / 100) / 10 : Math.round(ms / 1000));
  const whole = Math.floor(t);
  const s = `${pad(whole % 60)}${tenths ? `.${Math.round((t - whole) * 10)}` : ''}`;
  const m = Math.floor(whole / 60);
  return m < 60 ? `${m}:${s}` : `${Math.floor(m / 60)}:${pad(m % 60)}:${s}`;
}

/** The view { from, to } made `factor` times as long around `at` (a time), within the log. */
export function zoomed(view, whole, factor, at = (view.from + view.to) / 2) {
  const least = Math.min(LEAST_VIEW_MS, whole.to - whole.from);
  const length = Math.max(least, Math.min(whole.to - whole.from, (view.to - view.from) * factor));
  const share = (at - view.from) / (view.to - view.from || 1);
  return moved({ from: at - share * length, to: at + (1 - share) * length }, whole, 0);
}

/** The view moved by `ms`, and never past the ends. */
export function moved(view, whole, ms) {
  const length = view.to - view.from;
  const from = Math.max(whole.from, Math.min(whole.to - length, view.from + ms));
  return { from, to: from + length };
}

/** The first sample at or after `ms`. */
export function indexAt(times, ms) {
  let low = 0;
  let high = times.length;
  while (low < high) {
    const mid = (low + high) >> 1;
    if (times[mid] < ms) low = mid + 1;
    else high = mid;
  }
  return low;
}

/** The sample nearest to `ms`; -1 when there is none close to it. */
export function sampleAt(log, ms) {
  const after = indexAt(log.times, ms);
  const near = [after - 1, after].filter((i) => i >= 0 && i < log.times.length)
    .sort((a, b) => Math.abs(log.times[a] - ms) - Math.abs(log.times[b] - ms))[0];
  return near !== undefined && Math.abs(log.times[near] - ms) <= breakMs(log) / 2 ? near : -1;
}

/** The lowest and the highest that a value is in the view; null when it is not there. */
export function rangeIn(log, value, view) {
  let min = Infinity;
  let max = -Infinity;
  for (let i = indexAt(log.times, view.from); i < log.times.length && log.times[i] <= view.to; i++) {
    const v = value.data[i];
    if (v < min) min = v;
    if (v > max) max = v;
  }
  return min <= max ? { min, max } : null;
}

/** What the scale of a line goes from and to: its range with some room, and never no height at all. */
export function scaleFor(range, decimals = 0) {
  const least = 4 * 10 ** -decimals;
  const middle = (range.min + range.max) / 2;
  const half = Math.max(range.max - range.min, least) / 2 * 1.08;
  return { min: middle - half, max: middle + half };
}

/**
 * The line of a value as an SVG path in a box: { x, y, w, h }. Of what falls in one pixel the lowest and the highest
 * are drawn, so that a short peak shows, however long the view is.
 */
export function linePath(log, value, view, scale, box) {
  const { times } = log;
  const out = [];
  const perPixel = (view.to - view.from) / box.w;
  const y = (v) => (box.y + box.h * (1 - (v - scale.min) / (scale.max - scale.min))).toFixed(1);
  const most = breakMs(log);
  let last = -Infinity;     // the time of the last point
  let column = null;        // what is in the pixel of now
  const flush = () => {
    if (!column) return;
    const x = (box.x + column.x).toFixed(1);
    const points = column.minAt <= column.maxAt ? [column.min, column.max] : [column.max, column.min];
    out.push(`${column.start ? 'M' : 'L'}${x} ${y(points[0])}`);
    if (column.max !== column.min) out.push(`L${x} ${y(points[1])}`);
    else if (column.start) out.push(`L${x} ${y(points[0])}`);  // a point alone is a dot
    column = null;
  };
  // One before and one after, so that the line goes on to the edges.
  const from = Math.max(0, indexAt(times, view.from) - 1);
  const to = Math.min(times.length - 1, indexAt(times, view.to));
  for (let i = from; i <= to; i++) {
    const v = value.data[i];
    if (Number.isNaN(v)) { flush(); last = -Infinity; continue; }
    const x = Math.floor((times[i] - view.from) / perPixel * 2) / 2;
    const start = times[i] - last > most;
    if (column && (start || x - column.x >= 1)) flush();
    if (!column) column = { x, start, min: v, minAt: i, max: v, maxAt: i };
    else if (v < column.min) Object.assign(column, { min: v, minAt: i });
    else if (v > column.max) Object.assign(column, { max: v, maxAt: i });
    last = times[i];
  }
  flush();
  return out.join('');
}

const STEPS_S = [0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600];

/** The times below the graph, at most `most` of them: [{ ms, text }], counted from the start of the log. */
export function timeTicks(view, start, most) {
  const step = (STEPS_S.find((s) => (view.to - view.from) / 1000 / s <= most) || STEPS_S.at(-1)) * 1000;
  const out = [];
  for (let t = Math.ceil((view.from - start) / step) * step; t <= view.to - start; t += step) out.push({ ms: start + t, text: clockText(t, step < 1000) });
  return out;
}

/** Four values to begin with: how fast, how much throttle, the mixture and the pressure, or else the first ones. */
export function firstLines(log) {
  const usual = ['rpm', 'tps', 'afr', 'lambda', 'map'];
  const there = log.values.map((v, i) => ({ i, at: usual.indexOf(v.key), any: v.data.some((x) => !Number.isNaN(x)) })).filter((v) => v.any);
  const known = there.filter((v) => v.at >= 0).sort((a, b) => a.at - b.at);
  return [...known, ...there.filter((v) => v.at < 0)].slice(0, 4).map((v) => v.i);
}

/** How a log is called: when it began, or only its number. `start`: when its drive did, `from`: in that, both in ms. */
export function logTitle({ id, start, from }) {
  if (!start) return `Log ${id}`;
  return new Date(start + from).toLocaleString(undefined, { weekday: 'short', day: 'numeric', month: 'short', hour: '2-digit', minute: '2-digit' });
}

/** The name of its file, without what comes after the dot: "log-12-2026-12-23-1405". */
export function logFileName({ id, start, from }) {
  if (!start) return `log-${id}`;
  const d = new Date(start + from);
  return `log-${id}-${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}-${pad(d.getHours())}${pad(d.getMinutes())}`;
}
