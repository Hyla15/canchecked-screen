#!/usr/bin/env node
// Generates the seed profiles in profiles/<id>/ from their DBCs, and profiles/seeds.json
// with their ids (the first is the default active profile). The list is tools/profiles/index.mjs.
//   node tools/make_profile.mjs           writes what is out of date
//   node tools/make_profile.mjs --check   exits 1 if anything is out of date
//
// createdAt is kept from the existing profile.json and updatedAt only changes when the
// content changes, so running it twice changes nothing.

import { readFileSync, writeFileSync, mkdirSync, existsSync } from 'node:fs';
import { join, dirname, basename, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { buildProfile, toJsonText } from '../web/js/profile/build.js';
import { SEEDS } from './profiles/index.mjs';

export const root = join(dirname(fileURLToPath(import.meta.url)), '..');
export const SEEDS_FILE = 'profiles/seeds.json';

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

/** The text of profiles/seeds.json. */
export function renderSeedList(seeds = SEEDS) {
  return toJsonText({ profiles: seeds.map((s) => s.id) });
}

function stale(path, content) {
  return !existsSync(path) || Buffer.compare(readFileSync(path), Buffer.from(content)) !== 0;
}

async function main() {
  const check = process.argv.includes('--check');
  const now = new Date().toISOString().replace(/\.\d+Z$/, 'Z');
  const outOfDate = [];

  for (const def of SEEDS) {
    const dir = join(root, def.outDir);
    const old = existingTimes(def);
    let files = await renderProfile(def, old ?? { createdAt: now, updatedAt: now });
    const names = Object.keys(files).filter((name) => stale(join(dir, name), files[name]));
    if (!names.length) continue;
    outOfDate.push(`${def.outDir}: ${names.join(', ')}`);
    if (check) continue;
    if (old) files = await renderProfile(def, { createdAt: old.createdAt, updatedAt: now });
    mkdirSync(dir, { recursive: true });
    for (const [name, content] of Object.entries(files)) writeFileSync(join(dir, name), content);
    console.log(`Wrote ${def.outDir}: ${Object.keys(files).join(', ')}`);
  }

  const list = renderSeedList();
  if (stale(join(root, SEEDS_FILE), list)) {
    outOfDate.push(SEEDS_FILE);
    if (!check) {
      writeFileSync(join(root, SEEDS_FILE), list);
      console.log(`Wrote ${SEEDS_FILE}`);
    }
  }

  if (check && outOfDate.length) {
    console.error(`Out of date: ${outOfDate.join('; ')}. Run: node tools/make_profile.mjs`);
    process.exit(1);
  }
  if (!outOfDate.length) console.log('The seed profiles are up to date.');
}

const invokedDirectly = process.argv[1]
  && resolve(process.argv[1]).toLowerCase() === fileURLToPath(import.meta.url).toLowerCase();
if (invokedDirectly) await main();
