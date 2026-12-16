// What the scripts in this directory share: where the repository is, and whether a script was
// started itself or only imported (by a test or another script).

import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

export const root = join(dirname(fileURLToPath(import.meta.url)), '..');

/** True when `url` (a script's import.meta.url) is the script node was started with. */
export function isMain(url) {
  const started = process.argv[1];
  return !!started && resolve(started).toLowerCase() === fileURLToPath(url).toLowerCase();
}
