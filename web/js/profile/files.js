// The files of a profile as the browser makes them (docs/profile-schema.md): profile.json,
// signals.json from a DBC, ids, and the export file that holds a whole profile. Pure
// functions, tested with node (test/js/files.test.mjs).

import { parseDbc, decodeDbcBytes, toSignalsLayer } from '../dbc/parser.js';
import { autoMap } from './automap.js';
import { PROFILE_SCHEMA } from './build.js';
import { sha256Hex } from './sha256.js';
import { buildMapping, normalizeMapping } from './mapping.js';

export const EXPORT_FORMAT = 'canchecked-profile';
export const VALID_ID = /^[a-z0-9_-]{1,32}$/;
export const MAX_NAME_BYTES = 64;  // as the firmware (dash::kMaxProfileNameBytes)
export const MAX_DBC_BYTES = 4 * 1024 * 1024;

const utf8 = new TextEncoder();

export function nameBytes(name) {
  return utf8.encode(name).length;
}

/** An id for a new profile from its name: a-z, 0-9, _ and -, at most 32, not in `taken`. */
export function makeId(name, taken = []) {
  const used = new Set(taken);
  let base = String(name || '').normalize('NFKD').replace(/[̀-ͯ]/g, '').toLowerCase()
    .replace(/[^a-z0-9]+/g, '_').replace(/^_+|_+$/g, '').slice(0, 28).replace(/_+$/, '');
  if (!base) base = 'profile';
  if (!used.has(base)) return base;
  for (let n = 2; ; n++) {
    const id = `${base}_${n}`;
    if (!used.has(id)) return id;
  }
}

/** A name that is not in `names` yet: "EMU Black", "EMU Black (2)", ... */
export function uniqueName(name, names = []) {
  const used = new Set(names);
  if (!used.has(name)) return name;
  for (let n = 2; ; n++) {
    const s = `${name} (${n})`;
    if (!used.has(s)) return s;
  }
}

/** The name a DBC file suggests: its file name without extension, tidied. */
export function nameFromFile(fileName) {
  return String(fileName || 'Profile').replace(/\.[^.]*$/, '').replace(/[_]+/g, ' ').trim().slice(0, 40) || 'Profile';
}

/** Checks a profile name typed by the user. Returns an English message, or ''. */
export function checkName(name) {
  const n = String(name ?? '').trim();
  if (!n) return 'Give the profile a name.';
  if (nameBytes(n) > MAX_NAME_BYTES) return 'The name is too long (at most 64 bytes).';
  return '';
}

/**
 * The VERSION line of a DBC as worth showing: "" for the placeholder that CANdb++ writes
 * ("HIPBNYYYY...") and for long junk.
 */
export function cleanVersion(version) {
  const v = String(version || '').trim();
  return /^HIPBNY/.test(v) || v.length > 40 ? '' : v;
}

export function nowIso(date = new Date()) {
  return date.toISOString().replace(/\.\d{3}Z$/, 'Z');
}

/**
 * Parses DBC bytes into the signals layer. Throws an English message when the file is not
 * a usable DBC. Returns { dbc, signals, warnings }.
 */
export function readDbc(bytes) {
  if (bytes.length > MAX_DBC_BYTES) throw new Error('The file is larger than 4 MB; that is too large for the dashboard.');
  const text = decodeDbcBytes(bytes);
  const dbc = parseDbc(text);
  const signals = toSignalsLayer(dbc);
  const count = signals.messages.reduce((n, m) => n + m.signals.length, 0);
  if (!count) throw new Error('This file has no CAN signals. Is it a DBC file?');
  return { dbc, signals, warnings: dbc.warnings };
}

/**
 * profile.json. `source`: { fileName, bytes, version } of the DBC, or null for a profile of
 * own signals only.
 */
export async function makeProfileJson({ id, name, source = null, can = null, createdAt, updatedAt }) {
  const out = {
    schema: PROFILE_SCHEMA,
    id,
    name: name.trim(),
    createdAt,
    updatedAt: updatedAt ?? createdAt,
  };
  if (source) {
    out.source = {
      fileName: source.fileName,
      size: source.bytes.length,
      sha256: sha256Hex(source.bytes),
      version: cleanVersion(source.version),
    };
  }
  out.can = { bitrate: 500000, bitrateMode: 'auto', ...(can || {}) };
  return out;
}

/**
 * A new profile from a DBC, as the Profiles tab makes it: the signals mapped to channels
 * automatically, using the frames on the bus when there are any (`frames` as GET
 * /api/frames lists them). `taken`: the ids already on the dashboard. Resolves to
 * { id, auto, mapping, files } where `files` is what storeProfile() sends and `auto` the
 * autoMap() result.
 */
export async function newProfileFiles({ name, fileName, bytes, parsed = readDbc(bytes), frames = [], taken = [], createdAt, can = null }) {
  const auto = autoMap(parsed.signals, { frames });
  const mapping = buildMapping(parsed.signals, auto.channels, { auto: true });
  const id = makeId(name, taken);
  const profile = await makeProfileJson({
    id, name, source: { fileName, bytes, version: parsed.dbc.version }, can, createdAt: createdAt ?? nowIso(),
  });
  return {
    id, auto, mapping,
    files: { 'source.dbc': bytes, 'signals.json': parsed.signals, 'mapping.json': mapping, 'profile.json': profile },
  };
}

export function emptySignals() {
  return { schema: 1, messages: [] };
}

// ---- export file ---------------------------------------------------------------------

export function bytesToBase64(bytes) {
  let s = '';
  for (let i = 0; i < bytes.length; i += 0x8000) s += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
  return btoa(s);
}

export function base64ToBytes(text) {
  const s = atob(text);
  const out = new Uint8Array(s.length);
  for (let i = 0; i < s.length; i++) out[i] = s.charCodeAt(i);
  return out;
}

/** The export file of a profile: profile.json, mapping.json and the DBC (base64). */
export function makeExport({ profile, mapping, dbcBytes = null, exportedAt }) {
  return {
    format: EXPORT_FORMAT,
    schema: 1,
    exportedAt,
    profile,
    mapping,
    dbc: dbcBytes ? { fileName: profile.source?.fileName || 'source.dbc', base64: bytesToBase64(dbcBytes) } : null,
  };
}

export function exportFileName(profile) {
  return `${profile.id}.profile.json`;
}

/**
 * Reads an export file. Throws an English message when it is not one. Returns
 * { profile, mapping, dbcBytes, signals, warnings }: signals.json is made again from the DBC.
 */
export function readExport(text) {
  let doc;
  try {
    doc = JSON.parse(text);
  } catch (e) {
    throw new Error('This is not a profile file (it is not JSON).');
  }
  return readExportDoc(doc);
}

/** readExport() for what is no text any more, such as a profile in a backup. */
export function readExportDoc(doc) {
  if (!doc || doc.format !== EXPORT_FORMAT) throw new Error('This is not a profile file of this dashboard.');
  if (doc.schema !== 1) throw new Error('This profile file is from a newer version. Update the dashboard first.');
  const p = doc.profile;
  if (!p || typeof p.name !== 'string' || typeof p.id !== 'string') throw new Error('The profile file is incomplete.');
  let dbcBytes = null;
  let signals = emptySignals();
  let warnings = [];
  if (doc.dbc) {
    try {
      dbcBytes = base64ToBytes(doc.dbc.base64);
    } catch (e) {
      throw new Error('The DBC in the profile file is damaged.');
    }
    ({ signals, warnings } = readDbc(dbcBytes));
  }
  const mapping = normalizeMapping(doc.mapping);
  const entries = (m) => [m?.channels, m?.overrides, m?.manual].reduce((n, list) => n + Object.keys(list || {}).length, 0);
  const lost = entries(doc.mapping) - entries(mapping);
  if (lost) {
    warnings = [...warnings, `The file is damaged: ${lost === 1 ? 'one entry of its mapping names' : `${lost} entries of its mapping name`} no signal and ${lost === 1 ? 'is' : 'are'} left out. Check the channels under Advanced.`];
  }
  return { profile: p, mapping, dbcBytes, signals, warnings };
}

/**
 * What storeProfile() sends for a profile that readExport() gave. `change`: the fields of
 * profile.json that get another value than in the file ({ id, name, updatedAt }).
 */
export function exportedFiles(data, change = {}) {
  const profile = { ...data.profile, ...change };
  if (!data.dbcBytes) delete profile.source;
  const files = { 'signals.json': data.signals, 'mapping.json': data.mapping, 'profile.json': profile };
  if (data.dbcBytes) files['source.dbc'] = data.dbcBytes;
  return files;
}
