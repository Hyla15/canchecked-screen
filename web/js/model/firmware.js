// Checks a firmware file in the browser before it is uploaded, with the same rules as the
// dashboard (lib/dashcore/firmware_check), so a wrong file is refused before a long upload.
// The dashboard checks again while it receives the file.

export const CHIP_ESP32S3 = 9;
export const MARKER_PREFIX = '#CANDASH-FW#';
const HEADER_BYTES = 36;
const MAX_FIELDS = 120;

export function chipName(id) {
  const names = { 0: 'ESP32', 2: 'ESP32-S2', 5: 'ESP32-C3', 9: 'ESP32-S3', 12: 'ESP32-C2', 13: 'ESP32-C6', 16: 'ESP32-H2', 18: 'ESP32-P4' };
  return names[id] || `chip id ${id}`;
}

export function parseFirmwareId(text) {
  const id = {};
  for (const field of String(text).split(';')) {
    const eq = field.indexOf('=');
    if (eq < 0) continue;
    const key = field.slice(0, eq);
    const value = field.slice(eq + 1);
    if (key === 'app') id.app = value;
    else if (key === 'hw') id.hw = value;
    else if (key === 'ver') id.version = value;
  }
  return id.app && id.hw && id.version ? id : null;
}

// First valid marker in the bytes, or null.
export function findFirmwareId(bytes) {
  const prefix = Array.from(MARKER_PREFIX, (c) => c.charCodeAt(0));
  const first = prefix[0];
  for (let i = bytes.indexOf(first); i >= 0; i = bytes.indexOf(first, i + 1)) {
    let k = 1;
    while (k < prefix.length && bytes[i + k] === prefix[k]) k++;
    if (k < prefix.length) continue;
    let text = '';
    let j = i + prefix.length;
    for (; j < bytes.length && text.length <= MAX_FIELDS; j++) {
      const b = bytes[j];
      if (b === 0 || b < 0x20 || b > 0x7e) break;
      text += String.fromCharCode(b);
    }
    if (j < bytes.length && bytes[j] === 0) {
      const id = parseFirmwareId(text);
      if (id) return id;
    }
  }
  return null;
}

// expect: { chipId, app, hw } from GET /api/update.
export function checkFirmware(bytes, expect) {
  const chipId = expect?.chipId ?? CHIP_ESP32S3;
  if (bytes.length < HEADER_BYTES) return { ok: false, error: 'The file is too small to be firmware.' };
  if (bytes[0] !== 0xe9) return { ok: false, error: 'This is not a firmware file (no ESP32 image header).' };
  const chip = bytes[12] | (bytes[13] << 8);
  if (chip !== chipId) {
    return { ok: false, error: `This firmware is for an ${chipName(chip)}; the dashboard is an ${chipName(chipId)}.` };
  }
  const magic = (bytes[32] | (bytes[33] << 8) | (bytes[34] << 16) | (bytes[35] << 24)) >>> 0;
  if (magic !== 0xabcd5432) {
    return { ok: false, error: 'This is a bootloader or a full flash image, not an app update. Use firmware.bin.' };
  }
  const id = findFirmwareId(bytes);
  if (!id) {
    return { ok: false, error: 'This is not CAN dashboard firmware (for example the display test). It would leave the dashboard without its web page.' };
  }
  if (expect?.app && id.app !== expect.app) return { ok: false, error: `This is firmware for '${id.app}', not this dashboard.`, id };
  if (expect?.hw && id.hw !== expect.hw) {
    return { ok: false, error: `This dashboard firmware is built for other hardware ('${id.hw}'; this one is '${expect.hw}').`, id };
  }
  return { ok: true, id };
}

// Compares dotted versions ("0.3.0-dev" < "0.3.1"); suffixes after '-' sort before the release.
export function compareVersions(a, b) {
  const split = (v) => {
    const [main, pre] = String(v || '').split('-', 2);
    return { nums: main.split('.').map((n) => parseInt(n, 10) || 0), pre: pre || '' };
  };
  const x = split(a), y = split(b);
  for (let i = 0; i < Math.max(x.nums.length, y.nums.length); i++) {
    const d = (x.nums[i] || 0) - (y.nums[i] || 0);
    if (d) return Math.sign(d);
  }
  if (x.pre === y.pre) return 0;
  if (!x.pre) return 1;
  if (!y.pre) return -1;
  return x.pre < y.pre ? -1 : 1;
}
