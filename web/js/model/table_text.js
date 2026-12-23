// Tables as text, for a spreadsheet: a text that came from somewhere else (a name in a DBC, a file someone
// gave you) must never work as a formula there.

/**
 * `text` as a cell: one line, and not something that a spreadsheet calculates. Also not in the middle of it: a spreadsheet that
 * separates on `;` (Windows in Dutch or German) begins a new cell there, whatever quotes are around it.
 */
export function safeCell(text) {
  const line = String(text ?? '').replace(/[\u0000-\u001f\u007f-\u009f\u2028\u2029]+/g, ' ').replace(/;/g, ',').trim();
  return /^[=+\-@\uff1d\uff0b\uff0d\uff20]/.test(line) ? `'${line}` : line;
}

/** A number as a cell; '' for none. `decimals`: undefined for all it has. */
export function numberCell(v, decimals) {
  if (v === null || v === undefined || !Number.isFinite(v)) return '';
  return decimals === undefined ? String(v) : v.toFixed(decimals);
}
