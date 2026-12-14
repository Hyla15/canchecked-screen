// Builds the three layers of a profile from a DBC file (runs in the browser and in Node).
// Layer 1: source.dbc (untouched bytes). Layer 2: signals.json. Layer 3: mapping.json.
// See docs/profile-schema.md.

import { parseDbc, decodeDbcBytes, toSignalsLayer } from '../dbc/parser.js';
import { buildMapping } from './mapping.js';

export { buildMapping, findSignal, signalSnapshot } from './mapping.js';

export const PROFILE_SCHEMA = 1;

// The CAN bitrates a profile can have (kCanBitrates in lib/dashcore/src/dashcore/profile.h).
export const CAN_BITRATES = [125000, 250000, 500000, 1000000];

/** @param {Uint8Array} bytes */
export async function sha256Hex(bytes) {
  const digest = await globalThis.crypto.subtle.digest('SHA-256', bytes);
  return [...new Uint8Array(digest)].map((b) => b.toString(16).padStart(2, '0')).join('');
}

/**
 * @param {{id: string, name: string, fileName: string, dbcBytes: Uint8Array,
 *          channels: object, can?: object, createdAt: string, updatedAt?: string}} opts
 * @returns {Promise<{profile: object, signals: object, mapping: object, warnings: string[]}>}
 */
export async function buildProfile(opts) {
  const dbc = parseDbc(decodeDbcBytes(opts.dbcBytes));
  const signals = toSignalsLayer(dbc);
  const mapping = buildMapping(signals, opts.channels, { auto: false });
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
