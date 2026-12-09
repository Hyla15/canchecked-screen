#!/usr/bin/env node
// Generates the seed profile in profiles/<id>/ from its DBC.
//   node tools/make_profile.mjs           writes profiles/me442/
//   node tools/make_profile.mjs --check   exits 1 if the files are out of date
//
// createdAt is kept from the existing profile.json and updatedAt only changes when the
// content changes, so running it twice changes nothing.

import { readFileSync, writeFileSync, mkdirSync, existsSync } from 'node:fs';
import { join, dirname, basename, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { buildProfile, toJsonText } from '../web/js/profile/build.js';
import { ME442 } from './profiles/me442.mjs';

export const root = join(dirname(fileURLToPath(import.meta.url)), '..');

/** createdAt/updatedAt of the profile in the repository, or null. */
export function existingTimes(def) {
  const path = join(root, def.outDir, 'profile.json');
  if (!existsSync(path)) return null;
  const old = JSON.parse(readFileSync(path, 'utf8'));
  return { createdAt: old.createdAt, updatedAt: old.updatedAt };
}

/** Returns {fileName: contents} for the profile, without writing anything. */
export async function renderProfile(def, times) {
  const dbcBytes = new Uint8Array(readFileSync(join(root, def.dbc)));
  const built = await buildProfile({
    id: def.id,
    name: def.name,
    fileName: basename(def.dbc),
    dbcBytes,
    channels: def.channels,
    can: def.can,
    createdAt: times.createdAt,
    updatedAt: times.updatedAt,
  });
  if (built.warnings.length) throw new Error(`DBC warnings:\n${built.warnings.join('\n')}`);
  return {
    'profile.json': toJsonText(built.profile),
    'signals.json': toJsonText(built.signals),
    'mapping.json': toJsonText(built.mapping),
    'source.dbc': dbcBytes,
  };
}

function staleFiles(dir, files) {
  return Object.keys(files).filter((name) => {
    const path = join(dir, name);
    return !existsSync(path) || Buffer.compare(readFileSync(path), Buffer.from(files[name])) !== 0;
  });
}

async function main() {
  const check = process.argv.includes('--check');
  const def = ME442;
  const dir = join(root, def.outDir);
  const now = new Date().toISOString().replace(/\.\d+Z$/, 'Z');
  const old = existingTimes(def);

  let files = await renderProfile(def, old ?? { createdAt: now, updatedAt: now });
  const stale = staleFiles(dir, files);

  if (check) {
    if (stale.length) {
      console.error(`Out of date in ${def.outDir}: ${stale.join(', ')}. Run: node tools/make_profile.mjs`);
      process.exit(1);
    }
    console.log(`${def.outDir} is up to date.`);
    return;
  }
  if (!stale.length) {
    console.log(`${def.outDir} is up to date.`);
    return;
  }
  if (old) files = await renderProfile(def, { createdAt: old.createdAt, updatedAt: now });
  mkdirSync(dir, { recursive: true });
  for (const [name, content] of Object.entries(files)) writeFileSync(join(dir, name), content);
  console.log(`Wrote ${def.outDir}: ${Object.keys(files).join(', ')}`);
}

const invokedDirectly = process.argv[1]
  && resolve(process.argv[1]).toLowerCase() === fileURLToPath(import.meta.url).toLowerCase();
if (invokedDirectly) await main();
