// CAN identifiers: as text for people, as the key of a Map, and read from what someone typed.

/** CAN identifier as text: 0x360, or 0x18FF0A00 for an extended one. */
export function idText(id, ext) {
  return `0x${id.toString(16).toUpperCase().padStart(ext ? 8 : 3, '0')}`;
}

/** One key for an identifier and its kind: "864", or "x419360256" for an extended one. */
export function frameKey(id, ext) {
  return `${ext ? 'x' : ''}${id}`;
}

/** CAN identifier from text: "0x360", "360h", "864". NaN when it is none. */
export function parseCanId(text) {
  const t = String(text ?? '').trim().toLowerCase();
  if (/^0x[0-9a-f]+$/.test(t)) return parseInt(t.slice(2), 16);
  if (/^[0-9a-f]+h$/.test(t)) return parseInt(t.slice(0, -1), 16);
  if (/^\d+$/.test(t)) return parseInt(t, 10);
  return NaN;
}
