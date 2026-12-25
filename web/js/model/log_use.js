// What the web page makes of a log (model/log_file.js): a table for a spreadsheet, and the correction map of it.

import { NEW_MAP, correctionMap, mixtureUnit, usesTrim } from './correction_map.js';
import { numberCell, safeCell } from './table_text.js';

/** How a value is shown: its label and unit, the number in that unit and how many decimals. `own`: as it is in the log. */
export const asLogged = (v) => ({ label: v.label || v.key, unit: v.unit, decimals: v.decimals, shown: (x) => x });

const quoted = (cell) => (/[,"]/.test(cell) ? `"${cell.replace(/"/g, '""')}"` : cell);
const line = (cells) => `${cells.map(quoted).join(',')}\r\n`;

/**
 * The log as CSV, one line for each sample, in pieces for a Blob. `showOf(value)`: as asLogged(). The marks are in the last
 * column, in the first line at or after their time.
 */
export function logCsv(log, { showOf = asLogged } = {}) {
  const shows = log.values.map(showOf);
  // Excel only takes it for UTF-8 with this in front.
  const out = ['\ufeff', line(['Time (s)', ...shows.map((s) => safeCell(s.unit ? `${s.label} (${s.unit})` : s.label)), 'Marks'])];
  const zero = log.times.length ? log.times[0] : 0;
  let mark = 0;
  let piece = [];
  for (let i = 0; i < log.times.length; i++) {
    const ms = log.times[i];
    const names = [];
    while (mark < log.marks.length && (log.marks[mark].ms <= ms || i === log.times.length - 1)) names.push(markName(log.marks[mark++]));
    piece.push(line([
      numberCell((ms - zero) / 1000, 2),
      ...log.values.map((v, k) => numberCell(Number.isNaN(v.data[i]) ? null : shows[k].shown(v.data[i]), shows[k].decimals)),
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

export const markName = (m) => m.text || { alarm: 'Alarm', note: 'Note' }[m.kind] || 'Mark';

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
