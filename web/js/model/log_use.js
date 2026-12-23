// What the web page makes of a log (model/log_file.js): a table for a spreadsheet, and the correction map of it.

import { NEW_MAP, correctionMap, mixtureUnit, usesTrim } from './correction_map.js';
import { numberCell, safeCell } from './table_text.js';

/** How a value is shown: its label and unit, the number in that unit and how many decimals. `own`: as it is in the log. */
export const asLogged = (v) => ({ label: v.label || v.key, unit: v.unit, decimals: v.decimals, shown: (x) => x });

const quoted = (cell, separator) => (cell.includes(separator) || cell.includes('"') ? `"${cell.replace(/"/g, '""')}"` : cell);

const two = (n) => String(n).padStart(2, '0');
// As a spreadsheet takes it for a date, in the time of the phone.
const dateCell = (ms) => {
  const d = new Date(ms);
  return `${d.getFullYear()}-${two(d.getMonth() + 1)}-${two(d.getDate())} ${two(d.getHours())}:${two(d.getMinutes())}:${two(d.getSeconds())}`;
};

/**
 * The log as CSV, one line for each sample, in pieces for a Blob. `comma`: with a decimal comma and semicolons, as Excel in
 * Dutch wants it. `showOf(value)`: as asLogged(). The marks are in the last column, in the first line at or after their time.
 */
export function logCsv(log, { comma = false, showOf = asLogged } = {}) {
  const separator = comma ? ';' : ',';
  const line = (cells) => `${cells.map((c) => quoted(c, separator)).join(separator)}\r\n`;
  const shows = log.values.map(showOf);
  const { start } = log.info;
  // Excel only takes it for UTF-8 with this in front.
  const out = ['\ufeff', line(['Time (s)', ...(start ? ['Date and time'] : []), ...shows.map((s) => safeCell(s.unit ? `${s.label} (${s.unit})` : s.label)), 'Marks'])];
  const zero = log.times.length ? log.times[0] : 0;
  let mark = 0;
  let piece = [];
  for (let i = 0; i < log.times.length; i++) {
    const ms = log.times[i];
    const names = [];
    while (mark < log.marks.length && (log.marks[mark].ms <= ms || i === log.times.length - 1)) names.push(markName(log.marks[mark++]));
    piece.push(line([
      numberCell((ms - zero) / 1000, comma, 2), ...(start ? [dateCell(start + ms)] : []),
      ...log.values.map((v, k) => numberCell(Number.isNaN(v.data[i]) ? null : shows[k].shown(v.data[i]), comma, shows[k].decimals)),
      safeCell(names.join(' + ')),
    ]));
    if (piece.length === 2000) {
      out.push(piece.join(''));
      piece = [];
    }
  }
  out.push(piece.join(''));
  return out;
}

export const markName = (m) => m.text || (m.kind === 'alarm' ? 'Alarm' : 'Mark');

/**
 * The correction map that the dashboard would have made of this log, with the same rules (model/correction_map.js).
 * `options`: those of a map on a page. Returns { o, cells, units, missing, odd }; `missing`: the keys that it needs and the log
 * does not have.
 */
export function mapOfLog(log, options = NEW_MAP) {
  const column = (key) => (key ? log.values.find((v) => v.key === key) : undefined);
  const unitOf = (key) => (column(key) ? mixtureUnit(column(key).unit, key) : '');
  const units = { measured: unitOf(options.measured), target: unitOf(options.target) };
  const map = correctionMap(options, units);
  const parts = {
    across: options.across.key, up: options.up.key, measured: options.measured, target: options.target,
    trim: usesTrim(options) ? options.trim : '', warm: options.warm ? options.warmKey : '',
  };
  const columns = Object.entries(parts).map(([name, key]) => [name, column(key)?.data]);
  for (let i = 0; i < log.times.length; i++) {
    const now = {};
    for (const [name, data] of columns) now[name] = data && !Number.isNaN(data[i]) ? data[i] : null;
    map.step(now, log.times[i]);
  }
  const needed = [parts.across, parts.up, parts.measured, Number.isFinite(options.targetAt) ? '' : parts.target, parts.trim];
  return { o: options, cells: map.cells, units, missing: [...new Set(needed)].filter((key) => key && !column(key)), odd: map.oddCorrection };
}
