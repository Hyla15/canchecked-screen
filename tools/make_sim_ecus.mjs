#!/usr/bin/env node
// Generates src/sim/generated/sim_ecus.h: the ECUs the bench simulator can play, from the
// DBCs in test/fixtures (see docs/simulator.md).
//   node tools/make_sim_ecus.mjs           writes the file
//   node tools/make_sim_ecus.mjs --check   exits 1 if it is out of date
//   node tools/make_sim_ecus.mjs --local <file.dbc>[=id[:periodMs]] ...
//       writes src/sim/generated/sim_ecus_local.h (git ignores it): more ECUs, from DBC files
//       that may not be in the repository, for a bench test; the simulator offers them after
//       its next build. `--local` with no files removes it again.
//
// The DBCs are read with the web interface's own parser and automatic mapping, as the mock
// server does (tools/mock_server.mjs, carFrames), so on the bench a signal carries the same
// channel as in the mock and as after an upload of the same DBC.

import { existsSync, mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { basename, dirname, isAbsolute, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { decodeDbcBytes, parseDbc, toSignalsLayer } from '../web/js/dbc/parser.js';
import { autoMap } from '../web/js/profile/automap.js';

export const root = join(dirname(fileURLToPath(import.meta.url)), '..');
export const OUT = 'src/sim/generated/sim_ecus.h';
export const LOCAL_OUT = 'src/sim/generated/sim_ecus_local.h';

// Message rates: the DBC's GenMsgCycleTime where it has one, else `periods`, else 50 Hz.
// ME1_4 and the EMU DBC have none (ECUMaster's manual gives no rates); 0x340 at 10 Hz as in
// the mock server. Once the sniffer has seen the ME442 in the car, its real rates go into
// `periods`.
export const DEFAULT_PERIOD_MS = 20;
export const ECUS = [
  { id: 'me442', name: 'ME442', dbc: 'test/fixtures/ME1_4.dbc', periods: { 0x340: 100 } },
  { id: 'emu', name: 'ECUMaster EMU Black', dbc: 'test/fixtures/ECUMaster_EMU_Black_CAN_stream.dbc', periods: {} },
  { id: 'haltech', name: 'Haltech Broadcast V2', dbc: 'test/fixtures/Haltech_Broadcast_V2.dbc', periods: {} },
];

const frameKey = (id, ext) => `${ext ? 'x' : ''}${id}`;

/** GenMsgCycleTime per message ("x" before the id of an extended one), from the DBC text. */
export function cycleTimes(text) {
  const out = new Map();
  for (const m of text.matchAll(/^BA_\s+"GenMsgCycleTime"\s+BO_\s+(\d+)\s+(\d+)\s*;/gm)) {
    const raw = Number(m[1]);
    const ext = raw >= 0x80000000;
    const ms = Number(m[2]);
    if (ms > 0) out.set(frameKey(ext ? raw - 0x80000000 : raw, ext), ms);
  }
  return out;
}

/** Words of a signal name: Trigger_Counter and triggerCounter both give trigger, counter. */
const words = (name) => name.split(/[^A-Za-z0-9]+|(?<=[a-z0-9])(?=[A-Z])/).map((w) => w.toLowerCase()).filter(Boolean);
export const isCounter = (name) => words(name).some((w) => w === 'count' || w === 'counter' || w === 'alive');

/** "egt1" -> "Egt1", "afr_target" -> "AfrTarget": the dash::Channel name of a channel id. */
const enumName = (id) => id.split('_').map((p) => p[0].toUpperCase() + p.slice(1)).join('');

function num(n) {
  if (n === undefined || n === null) return '0';
  if (!Number.isFinite(n)) throw new Error(`not a finite number: ${n}`);
  return Object.is(n, -0) ? '0' : String(n);
}

const cString = (s) => `"${String(s).replace(/[\\"]/g, '\\$&').replace(/[^\x20-\x7e]/g, '?')}"`;
const ORDER = { intel: 'ByteOrder::Intel', motorola: 'ByteOrder::Motorola' };
const TYPE = { int: 'ValueType::Integer', float32: 'ValueType::Float32', float64: 'ValueType::Float64' };

function flagBits(sig) {
  let bits = 0n;
  for (const k of Object.keys(sig.bits || {})) if (Number(k) < sig.len) bits |= 1n << BigInt(k);
  return bits;
}

/** The table of one ECU: messages with their period and signals with what they carry. */
export function ecuTable(def) {
  const bytes = new Uint8Array(readFileSync(isAbsolute(def.dbc) ? def.dbc : join(root, def.dbc)));
  const text = decodeDbcBytes(bytes);
  const layer = toSignalsLayer(parseDbc(text));
  const map = autoMap(layer).channels;
  const channelOf = new Map(Object.entries(map).map(([ch, m]) => [`${frameKey(m.msg, m.ext)}:${m.signal}`, { ch, convert: m.convert }]));
  const cycles = cycleTimes(text);
  const messages = [...layer.messages]
    .sort((a, b) => (a.ext - b.ext) || (a.id - b.id))
    .map((m) => {
      const key = frameKey(m.id, m.ext);
      const signals = m.signals
        .filter((s) => !(s.mux && s.mux.role !== 'multiplexor' && s.mux.value !== 0))  // page 0 only
        .map((s) => {
          const mapped = channelOf.get(`${key}:${s.name}`);
          let kind = 'Wave';
          if (s.mux?.role === 'multiplexor') kind = 'Multiplexor';
          else if (mapped) kind = 'Channel';
          else if (isCounter(s.name)) kind = 'Counter';
          return {
            name: s.name, start: s.start, len: s.len, order: s.order, signed: !!s.signed, type: s.type || 'int',
            factor: s.factor, offset: s.offset, min: s.min ?? 0, max: s.max ?? 0, kind,
            channel: kind === 'Channel' ? mapped.ch : null,
            scale: mapped?.convert?.scale ?? 1, convOffset: mapped?.convert?.offset ?? 0,
            flags: flagBits(s),
          };
        });
      const periodMs = cycles.get(key) ?? def.periods[m.id] ?? def.periodMs ?? DEFAULT_PERIOD_MS;
      return { id: m.id, ext: !!m.ext, name: m.name, dlc: m.dlc, periodMs, signals };
    });
  return { ...def, file: basename(def.dbc), messages, channels: Object.keys(map) };
}

function renderEcu(t, prefix) {
  const lines = [];
  lines.push(`// ${t.name}, from ${t.file}: ${t.messages.length} messages,`);
  lines.push(`// channels ${t.channels.join(', ')}.`);
  lines.push(`static const SimSignal k${prefix}Signals[] = {`);
  const msgs = [];
  let index = 0;
  for (const m of t.messages) {
    const idHex = `0x${m.id.toString(16).toUpperCase()}`;
    lines.push(`    // ${idHex} ${m.name}, every ${m.periodMs} ms`);
    for (const s of m.signals) {
      const layout = `{${s.start}, ${s.len}, ${ORDER[s.order]}, ${s.signed}, ${TYPE[s.type]}, ${num(s.factor)}, ${num(s.offset)}}`;
      const ch = s.channel ? `Channel::${enumName(s.channel)}` : 'Channel::Count';
      const flags = s.flags ? `0x${s.flags.toString(16).toUpperCase()}ull` : '0';
      lines.push(`    {${cString(s.name)}, ${layout}, SignalKind::${s.kind}, ${ch}, ${num(s.scale)}, ${num(s.convOffset)}, ` +
        `${num(s.min)}, ${num(s.max)}, ${flags}},`);
    }
    msgs.push(`    {${cString(m.name)}, ${idHex}, ${m.ext}, ${m.dlc}, ${m.periodMs}, ${index}, ${m.signals.length}},`);
    index += m.signals.length;
  }
  lines.push('};');
  lines.push(`static const SimMessage k${prefix}Messages[] = {`, ...msgs, '};');
  return { text: lines.join('\n'), signalCount: index };
}

/** "ms_dash" -> "MsDash": a C++ name part from an ECU id. */
const prefixOf = (id) => id.split(/[^A-Za-z0-9]+/).filter(Boolean).map((p) => p[0].toUpperCase() + p.slice(1)).join('');

/** The text of src/sim/generated/sim_ecus.h, or with `local` of sim_ecus_local.h. */
export function renderSimEcus(ecus = ECUS, local = false) {
  const parts = [];
  const entries = [];
  for (const def of ecus) {
    const t = ecuTable(def);
    const prefix = (local ? 'Local' : '') + prefixOf(def.id);
    const r = renderEcu(t, prefix);
    parts.push(r.text);
    entries.push(`    {${cString(def.id)}, ${cString(def.name)}, ${cString(t.file)}, k${prefix}Messages, ${t.messages.length}, ` +
      `k${prefix}Signals, ${r.signalCount}},`);
  }
  const head = local
    ? ['// Generated by tools/make_sim_ecus.mjs --local, for a bench test only: git ignores this file.',
      `// From ${ecus.map((d) => basename(d.dbc)).join(', ')}.`]
    : ['// Generated by tools/make_sim_ecus.mjs from the DBCs in test/fixtures. Do not edit: change',
      '// the generator or a DBC and run `node tools/make_sim_ecus.mjs` (npm test checks it).'];
  const ns = local ? 'sim_ecus_local' : 'sim_ecus';
  return [
    ...head,
    '#pragma once',
    '',
    '#include <cstddef>',
    '',
    '#include "dashcore/sim_ecu.h"',
    '',
    `namespace ${ns} {`,
    '',
    'using dash::ByteOrder;',
    'using dash::Channel;',
    'using dash::ValueType;',
    'using dash::sim::SignalKind;',
    'using dash::sim::SimEcu;',
    'using dash::sim::SimMessage;',
    'using dash::sim::SimSignal;',
    '',
    ...parts.flatMap((p) => [p, '']),
    'static const SimEcu kEcus[] = {',
    ...entries,
    '};',
    'constexpr size_t kEcuCount = sizeof(kEcus) / sizeof(kEcus[0]);',
    '',
    `}  // namespace ${ns}`,
    '',
  ].join('\n');
}

/** `file.dbc[=id[:periodMs]]` -> an ECU definition; without an id, one from the file name. */
export function localEcu(arg) {
  const [file, rest = ''] = arg.split('=');
  const [idPart, period] = rest.split(':');
  const id = (idPart || basename(file).replace(/\.dbc$/i, '')).toLowerCase().replace(/[^a-z0-9]+/g, '_');
  if (ECUS.some((e) => e.id === id)) throw new Error(`the id '${id}' is taken by a repository ECU`);
  const periodMs = period ? Number(period) : undefined;
  return { id, name: basename(file).replace(/\.dbc$/i, ''), dbc: resolve(file), periods: {}, periodMs };
}

function writeLocal(args) {
  const path = join(root, LOCAL_OUT);
  if (args.length === 0) {
    if (existsSync(path)) rmSync(path);
    console.log(`Removed ${LOCAL_OUT}; build the simulator again.`);
    return;
  }
  const ecus = args.map(localEcu);
  mkdirSync(dirname(path), { recursive: true });
  writeFileSync(path, renderSimEcus(ecus, true));
  for (const def of ecus) {
    const t = ecuTable(def);
    console.log(`${def.id}: ${t.messages.length} messages, channels ${t.channels.join(', ') || 'none'}`);
  }
  console.log(`Wrote ${LOCAL_OUT}; build the simulator again.`);
}

function main() {
  const at = process.argv.indexOf('--local');
  if (at >= 0) {
    writeLocal(process.argv.slice(at + 1));
    return;
  }
  const text = renderSimEcus();
  const path = join(root, OUT);
  const same = existsSync(path) && readFileSync(path, 'utf8') === text;
  if (process.argv.includes('--check')) {
    if (!same) {
      console.error(`${OUT} is out of date. Run: node tools/make_sim_ecus.mjs`);
      process.exit(1);
    }
    console.log(`${OUT} is up to date.`);
    return;
  }
  if (same) {
    console.log(`${OUT} is up to date.`);
    return;
  }
  mkdirSync(dirname(path), { recursive: true });
  writeFileSync(path, text);
  console.log(`Wrote ${OUT}`);
}

const invokedDirectly = process.argv[1]
  && resolve(process.argv[1]).toLowerCase() === fileURLToPath(import.meta.url).toLowerCase();
if (invokedDirectly) main();
