#!/usr/bin/env node
// Profiles on a dashboard on the network, for bench tests (tools/bench.py, docs/simulator.md):
// a new profile from a DBC made exactly as the Profiles tab makes it (the frames on the bus,
// the automatic mapping, the same files and commit), and switching or deleting profiles.
//
//   node tools/bench_profile.mjs --host 192.168.178.26 make test/fixtures/ECUMaster_EMU_Black_CAN_stream.dbc "Bench EMU"
//        [--bitrate 500 [--fixed]] [--no-frames]       prints the mapping it made as JSON
//   node tools/bench_profile.mjs --host ... list | activate <id> | delete <id>
//   node tools/bench_profile.mjs --host ... decode   the active profile's channels, read by
//        the web page's decoder from the frames in /api/frames: a check of the dashboard's
//        own decoder that does not go through it (tools/bench.py compare)
//
// The page also adds the new channels to the screen's value list; this tool does not, so a
// bench run leaves the screen alone.

import { readFileSync } from 'node:fs';
import { basename } from 'node:path';
import { toJsonText } from '../web/js/profile/build.js';
import { newProfileFiles, readDbc } from '../web/js/profile/files.js';
import { decodeSignal, hexToBytes } from '../web/js/dbc/decode.js';
import { effectiveSignal } from '../web/js/profile/mapping.js';

function option(name, fallback = null) {
  const i = process.argv.indexOf(`--${name}`);
  return i > 0 && i + 1 < process.argv.length ? process.argv[i + 1] : fallback;
}
const flag = (name) => process.argv.includes(`--${name}`);
const positional = process.argv.slice(2).filter((a, i, all) => !a.startsWith('--') && !(i > 0 && ['--host', '--bitrate'].includes(all[i - 1])));

const host = option('host', process.env.DASH_HOST || '');
if (!host) {
  console.error('Give the dashboard with --host <address> (the console command "wifi" shows it).');
  process.exit(2);
}
const base = `http://${host}`;

async function call(method, path, body, { timeout = 30000, type = 'application/json' } = {}) {
  const init = { method, headers: {}, signal: AbortSignal.timeout(timeout) };
  if (method !== 'GET') init.headers['Content-Type'] = type;  // the dashboard refuses other types (415)
  if (body !== undefined) init.body = body;
  // A GET is tried three times: over Wi-Fi a single request sometimes gets no answer.
  let res;
  for (let attempt = 1; ; attempt++) {
    try {
      res = await fetch(base + path, { ...init, signal: AbortSignal.timeout(timeout) });
      break;
    } catch (e) {
      if (method !== 'GET' || attempt >= 3) throw e;
      await new Promise((r) => setTimeout(r, 500));
    }
  }
  const text = await res.text();
  let data = null;
  try {
    data = JSON.parse(text);
  } catch (e) {
    data = { text };
  }
  if (!res.ok) throw new Error(`${method} ${path}: ${res.status} ${(data && data.error) || text}`);
  return data;
}

// As liveFrames() in web/js/profile/device.js: the IDs seen in the last 5 s.
async function liveFrames() {
  const data = await call('GET', '/api/frames');
  return (data.frames || []).filter((f) => f.n > 0 && !(f.age > 5000));
}

// As storeProfile() in web/js/profile/device.js: every file, then one commit.
async function store(id, files, activate) {
  const names = Object.keys(files);
  names.sort((a, b) => (b === 'source.dbc') - (a === 'source.dbc'));
  for (const name of names) {
    const v = files[name];
    const body = v instanceof Uint8Array ? v : typeof v === 'string' ? v : toJsonText(v);
    await call('PUT', `/api/profiles/file?id=${encodeURIComponent(id)}&name=${encodeURIComponent(name)}`, body,
      { type: 'application/octet-stream', timeout: 120000 });
  }
  return call('POST', '/api/profiles/commit', JSON.stringify({ id, files: names, activate }), { timeout: 60000 });
}

async function make(dbcPath, name) {
  const bytes = new Uint8Array(readFileSync(dbcPath));
  const parsed = readDbc(bytes);
  const frames = flag('no-frames') ? [] : await liveFrames();
  const list = await call('GET', '/api/profiles');
  const kbps = option('bitrate');
  const can = kbps ? { bitrate: Number(kbps) * 1000, bitrateMode: flag('fixed') ? 'fixed' : 'auto' } : null;
  const { id, auto, files } = await newProfileFiles({
    name, fileName: basename(dbcPath), bytes, parsed, frames, taken: list.profiles.map((p) => p.id), can,
  });
  const res = await store(id, files, !flag('no-activate'));
  return {
    id,
    framesOnBus: frames.length,
    live: auto.live,
    busMismatch: auto.busMismatch,
    dbcWarnings: parsed.warnings,
    found: auto.found.map((f) => ({
      channel: f.channel, msg: f.msg, ext: f.ext, msgName: f.msgName, signal: f.signal, unit: f.unit,
      convert: f.convert || null, value: f.value ?? null, plausible: f.plausible ?? null, alternatives: f.alternatives,
    })),
    notReceived: auto.notReceived.map((n) => ({ channel: n.channel, msg: n.msg, ext: n.ext, msgName: n.msgName, signal: n.signal })),
    commit: { created: res.created, warnings: res.warnings, loaded: res.loaded },
  };
}

async function decode() {
  const { active } = await call('GET', '/api/profiles');
  const file = (name) => call('GET', `/api/profiles/file?id=${encodeURIComponent(active)}&name=${name}`);
  const [signals, mapping, { frames }] = await Promise.all([file('signals.json'), file('mapping.json'), call('GET', '/api/frames')]);
  const values = {};
  for (const [channel, ref] of Object.entries(mapping.channels || {})) {
    const eff = effectiveSignal(signals, mapping, ref);
    const f = eff && frames.find((x) => x.id === eff.msg && !!x.ext === eff.ext && x.n > 0);
    let v = f ? decodeSignal(hexToBytes(f.data), f.dlc, eff.sig) : null;
    if (v !== null && ref.convert) v = v * ref.convert.scale + ref.convert.offset;
    values[channel] = v;
  }
  return { profile: active, values };
}

async function main() {
  const [cmd, a1, a2] = positional;
  let out;
  if (cmd === 'make' && a1) out = await make(a1, a2 || basename(a1).replace(/\.dbc$/i, ''));
  else if (cmd === 'list') out = await call('GET', '/api/profiles');
  else if (cmd === 'decode') out = await decode();
  else if (cmd === 'activate' && a1) out = await call('POST', '/api/profiles/active', JSON.stringify({ id: a1 }), { timeout: 60000 });
  else if (cmd === 'delete' && a1) out = await call('DELETE', `/api/profiles?id=${encodeURIComponent(a1)}`);
  else {
    console.error('Use: make <dbc> [name] | list | activate <id> | delete <id> | decode  (see the top of this file)');
    process.exit(2);
  }
  console.log(JSON.stringify(out, null, 2));
}

main().catch((e) => {
  console.error(e.message || String(e));
  process.exit(1);
});
