// Profiles on the dashboard (docs/web-api.md, Profiles): reading their files, and storing
// files all at once (upload each, then commit).

import { api, download, upload } from '../api.js';
import { toJsonText } from './build.js';
import { makeExport, nowIso } from './files.js';

const q = (id, name) => `id=${encodeURIComponent(id)}&name=${encodeURIComponent(name)}`;

export function listProfiles() {
  return api('GET', '/api/profiles');
}

export function readJsonFile(id, name) {
  return api('GET', `/api/profiles/file?${q(id, name)}`, undefined, { timeout: 20000 });
}

export function readBytesFile(id, name) {
  return download(`/api/profiles/file?${q(id, name)}`);
}

/** The export file of a profile on the dashboard, as an object (makeExport). */
export async function exportOf(id) {
  const [profile, mapping] = await Promise.all([readJsonFile(id, 'profile.json'), readJsonFile(id, 'mapping.json')]);
  const dbcBytes = profile.source ? await readBytesFile(id, 'source.dbc') : null;
  return makeExport({ profile, mapping, dbcBytes, exportedAt: nowIso() });
}

/** The names in `files` in the order to send them: the DBC first, as it is the largest, and the
 * most likely to fail on a weak connection. */
export function sendOrder(files) {
  return Object.keys(files).sort((a, b) => (b === 'source.dbc') - (a === 'source.dbc'));
}

/** What to send for a file given as bytes, text or the object for a JSON file. */
export function fileContent(v) {
  return v instanceof Uint8Array || typeof v === 'string' ? v : toJsonText(v);
}

/** The frames of an answer of GET /api/frames that are on the bus now: seen in the last 5 s. */
export function onBusNow(data) {
  return (data.frames || []).filter((f) => f.n > 0 && !(f.age > 5000));
}

/**
 * Stores files of profile `id`: { 'mapping.json': object | text, 'source.dbc': Uint8Array }.
 * Nothing changes on the dashboard until all of them arrived; then the dashboard checks the
 * profile and switches to the new files at once. `onProgress(text)` follows the upload.
 * Resolves to the commit answer ({created, warnings, loaded, ...}).
 */
export async function storeProfile(id, files, { activate = false, onProgress = () => {} } = {}) {
  const names = sendOrder(files);
  for (const [i, name] of names.entries()) {
    const content = fileContent(files[name]);
    const body = content instanceof Uint8Array ? content : new Blob([content], { type: 'application/json' });
    const label = `Sending ${name} (${i + 1} of ${names.length})`;
    onProgress(label);
    // Not "nothing": a log may have made way for what did arrive (the Logs tab says which).
    await upload(`/api/profiles/file?${q(id, name)}`, body, (f) => onProgress(`${label}: ${Math.round(f * 100)}%`), { method: 'PUT', same: 'The profile was not changed' });
  }
  onProgress('The dashboard checks the profile…');
  return api('POST', '/api/profiles/commit', { id, files: names, activate }, { timeout: 30000 });
}

/**
 * What it means that the dashboard could not load the stored profile, and why (`problem`): it uses
 * the built-in copy of the same profile (`fromSeed`), or none.
 */
export function profileProblemText(fromSeed, problem) {
  return (fromSeed
    ? `The dashboard could not load the profile and uses its built-in copy, without changes of your own. ${problem}`
    : `The dashboard has no profile that it can use, so there are no values and NO ALERTS. ${problem} Choose or upload one on the Profiles tab.`).trim();
}

/** What the dashboard noted when it stored or loaded a profile, as lines of text. */
export function loadedLines(res) {
  const { loaded = null, warnings = [] } = res || {};
  const fallback = loaded && (loaded.fromSeed || loaded.problem);
  return [
    ...(fallback ? [profileProblemText(loaded.fromSeed, loaded.problem || '')] : []),
    ...(warnings || []),
  ];
}

export function activateProfile(id) {
  return api('POST', '/api/profiles/active', { id }, { timeout: 30000 });
}

/** Puts a built-in profile (GET /api/profiles `builtins`) back in the list; not activated. */
export function addBuiltinProfile(id) {
  return api('POST', '/api/profiles/builtin', { id }, { timeout: 30000 });
}

export function deleteProfile(id) {
  return api('DELETE', `/api/profiles?id=${encodeURIComponent(id)}`);
}

/** The CAN frames on the bus now (GET /api/frames), or [] when there are none. */
export async function liveFrames() {
  try {
    return onBusNow(await api('GET', '/api/frames'));
  } catch (e) {
    return [];
  }
}
