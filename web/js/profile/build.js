// Builds the three layers of a profile from a DBC file (runs in the browser and in Node).
// Layer 1: source.dbc (untouched bytes). Layer 2: signals.json. Layer 3: mapping.json.
// See docs/profile-schema.md.

import { parseDbc, decodeDbcBytes, toSignalsLayer } from '../dbc/parser.js';

export const PROFILE_SCHEMA = 1;

/** @param {Uint8Array} bytes */
export async function sha256Hex(bytes) {
  const digest = await globalThis.crypto.subtle.digest('SHA-256', bytes);
  return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

/** The fields of a signal that decide its decoded value; stored when a channel is mapped. */
export function signalSnapshot(sig) {
  const { start, len, order, signed, type, factor, offset, unit } = sig;
  return { start, len, order, signed, type, factor, offset, unit };
}

export function findSignal(signalsLayer, ref) {
  const msg = signalsLayer.messages.find((m) => m.id === ref.msg && m.ext === !!ref.ext);
  const sig = msg?.signals.find((s) => s.name === ref.signal);
  return sig ? { msg, sig } : null;
}

/**
 * Builds mapping.json from a channel table such as {rpm: {msg: 768, signal: 'RPM'}}.
 * Every referenced signal must exist.
 */
export function buildMapping(signalsLayer, channelTable, { auto = false } = {}) {
  const channels = {};
  const snapshot = {};
  for (const [ch, ref] of Object.entries(channelTable)) {
    const full = { msg: ref.msg, ext: !!ref.ext, signal: ref.signal };
    const found = findSignal(signalsLayer, full);
    if (!found) throw new Error(`Channel ${ch}: signal ${ref.signal} not found in message ${ref.msg}.`);
    channels[ch] = { ...full, auto, convert: ref.convert ?? null };
    snapshot[ch] = { msg: full.msg, ext: full.ext, signal: full.signal, ...signalSnapshot(found.sig) };
  }
  return { schema: PROFILE_SCHEMA, channels, overrides: [], manual: [], snapshot };
}

/**
 * @param {{id: string, name: string, fileName: string, dbcBytes: Uint8Array,
 *          channels: object, can?: object, createdAt: string, updatedAt?: string}} opts
 * @returns {Promise<{profile: object, signals: object, mapping: object, warnings: string[]}>}
 */
export async function buildProfile(opts) {
  const dbc = parseDbc(decodeDbcBytes(opts.dbcBytes));
  const signals = toSignalsLayer(dbc);
  const mapping = buildMapping(signals, opts.channels);
  const profile = {
    schema: PROFILE_SCHEMA,
    id: opts.id,
    name: opts.name,
    createdAt: opts.createdAt,
    updatedAt: opts.updatedAt ?? opts.createdAt,
    source: {
      fileName: opts.fileName,
      size: opts.dbcBytes.length,
      sha256: await sha256Hex(opts.dbcBytes),
      version: dbc.version,
    },
    can: { bitrate: 500000, bitrateMode: 'auto', ...opts.can },
  };
  return { profile, signals, mapping, warnings: dbc.warnings };
}

/** Pretty JSON with a trailing newline, as stored in the repository and on the device. */
export function toJsonText(obj) {
  return `${JSON.stringify(obj, null, 2)}\n`;
}
