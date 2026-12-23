// The backup file (docs/profile-schema.md): the screen settings, brightness, rotation, touch and the motion
// sensor's settings, and every profile in one JSON file. Made and put back by the page with the dashboard's normal API
// (pages/backup_card.js). Pure functions, tested with node (test/js/backup.test.mjs).
//
// Not in it: Wi-Fi settings (the dashboard never gives a password away) and pictures and GIFs.

import { filesOf } from '../model/item_art.js';
import { checkName, readExportDoc, VALID_ID } from './files.js';
import { sha256Hex } from './sha256.js';
import { MAX_TURN, motionOf } from '../model/motion.js';
import { hotOf } from '../model/screen.js';

export const BACKUP_FORMAT = 'canchecked-backup';

// What a backup keeps of GET /api/device. Touch, the motion sensor and dimming when hot came later: a backup without them
// leaves them as they are. That the sensor is levelled is not in it: that goes with where it is now.
function deviceSettings(device) {
  const out = { brightness: device.brightness, rotation: device.rotation };
  if (typeof device.touch === 'boolean') out.touch = device.touch;
  if (device.hot) out.hot = hotOf(device);
  const motion = motionOf(device);
  if (motion) out.motion = { filter: motion.filter, turn: Math.max(-MAX_TURN, Math.min(MAX_TURN, Math.round(motion.turn))) };
  return out;
}

/**
 * The backup file. `screen`: display.json, `device`: the answer of GET /api/device, `active`: the
 * id of the active profile, `profiles`: their export files (makeExport).
 */
export function makeBackup({ savedAt, firmware, screen, device, active, profiles }) {
  return {
    format: BACKUP_FORMAT,
    schema: 1,
    savedAt,
    firmware,
    screen,
    device: deviceSettings(device),
    active,
    profiles,
  };
}

export function backupFileName(savedAt) {
  return `dashboard-${savedAt.slice(0, 10)}.backup.json`;
}

const isObject = (v) => !!v && typeof v === 'object' && !Array.isArray(v);
const textOf = (v) => (typeof v === 'string' ? v : '');
const isWhole = (v, max) => Number.isInteger(v) && v >= 0 && v <= max;

// One profile of the file, read and checked; throws a message that names it.
function readProfile(doc) {
  const name = textOf(isObject(doc) && isObject(doc.profile) && doc.profile.name) || 'without a name';
  let data;
  try {
    data = readExportDoc(doc);
  } catch (e) {
    throw new Error(`The backup is damaged, in the profile "${name}": ${e.message}`);
  }
  const { id, source } = data.profile;
  if (!VALID_ID.test(id) || checkName(name)) throw new Error(`The backup is damaged: the profile "${name}" has no usable name.`);
  // profile.json has the fingerprint of the DBC, so a changed byte in it is noticed.
  if (source && (!data.dbcBytes || (source.sha256 && sha256Hex(data.dbcBytes) !== source.sha256))) {
    throw new Error(`The backup is damaged: the DBC of the profile "${name}" is not the one that was saved.`);
  }
  return data;
}

/**
 * Reads a backup file. Throws an English message when anything in it cannot be used, so nothing is
 * put back from a damaged file. Returns { savedAt, firmware, screen, device, active, profiles },
 * the profiles as readExport() gives them.
 */
export function readBackup(text) {
  let doc;
  try {
    doc = JSON.parse(text);
  } catch (e) {
    throw new Error('This is not a backup, or only a part of one (it is not JSON).');
  }
  if (isObject(doc) && doc.format === 'canchecked-profile') {
    throw new Error('This file holds one profile, not a backup. Import it on the Profiles tab.');
  }
  if (!isObject(doc) || doc.format !== BACKUP_FORMAT) throw new Error('This is not a backup of this dashboard.');
  if (doc.schema !== 1) throw new Error('This backup is from a newer version. Update the dashboard first.');
  const { screen, device } = doc;
  if (!isObject(screen) || !Array.isArray(screen.pages) || !screen.pages.length || !Array.isArray(screen.values)) {
    throw new Error('The backup is damaged: it has no screen settings.');
  }
  if (!isObject(device) || !isWhole(device.brightness, 255) || !isWhole(device.rotation, 3)) {
    throw new Error('The backup is damaged: the brightness or the rotation is missing.');
  }
  if (!Array.isArray(doc.profiles) || !doc.profiles.length) throw new Error('The backup is damaged: it has no profiles.');
  const profiles = doc.profiles.map(readProfile);
  const ids = profiles.map((p) => p.profile.id);
  if (new Set(ids).size < ids.length) throw new Error('The backup is damaged: it has the same profile twice.');
  if (!ids.includes(doc.active)) throw new Error('The backup is damaged: the profile that was in use is not in it.');
  return {
    savedAt: textOf(doc.savedAt), firmware: textOf(doc.firmware), screen,
    device: deviceSettings(device), active: doc.active, profiles,
  };
}

/** The pictures and GIFs (ids "1" to "32") that the pages of `screen` need, without doubles. */
export function backgroundFiles(screen) {
  return [...new Set(screen.pages.flatMap(filesOf))];
}
