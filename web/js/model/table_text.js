// Tables as text, for a spreadsheet: a text that came from somewhere else (a name in a DBC, a file someone
// gave you) must never work as a formula there.

/** `text` as a cell: one line, and not something that a spreadsheet calculates. */
export function safeCell(text) {
  const line = String(text ?? '').replace(/[\u0000-\u001f\u007f-\u009f\u2028\u2029]+/g, ' ').trim();
  return /^[=+\-@\uff1d\uff0b\uff0d\uff20]/.test(line) ? `'${line}` : line;
}

/** A number as a cell, with a comma for a spreadsheet in Dutch; '' for none. `decimals`: undefined for all it has. */
export function numberCell(v, comma, decimals) {
  if (v === null || v === undefined || !Number.isFinite(v)) return '';
  const s = decimals === undefined ? String(v) : v.toFixed(decimals);
  return comma ? s.replace('.', ',') : s;
}
