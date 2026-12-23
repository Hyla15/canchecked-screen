// Plays a log of the dashboard on the bench simulator (docs/simulator.md): every value goes to its console as
// `set <channel> <value>`, and the simulator sends it on the CAN bus in the messages of the ECU that it plays.
//
//   node tools/replay_log.mjs <file.mxlog> --port=COM5 [--speed=4] [--loop]
//   node tools/replay_log.mjs <file.mxlog>            only says what is in it
//
// The port is the simulator's, never the dashboard's: that would take the lines for commands of its own. While the ECU was
// silent in the log, the simulator stops sending. Only channels can be played (rpm, clt, ...): no raw signals of a DBC, and no
// G-forces or differences, which the dashboard makes itself. No dependencies: the port is set with `mode` or `stty`.

import { execFileSync } from 'node:child_process';
import { closeSync, openSync, writeSync } from 'node:fs';

import { CHANNELS } from '../web/js/profile/channels.js';
import { clockText } from '../web/js/model/log_view.js';
import { isMain } from './cli.mjs';
import { LogPlayer, openLog, speedOf } from './log_player.mjs';

const EVERY_MS = 50;

const isChannel = (key) => CHANNELS.some((c) => c.id === key);

/** What the simulator has to be told to go from `before` to the values of now: lines without their ends. `before` is brought up to date. */
export function linesFor(player, before) {
  const out = [];
  if (player.quiet !== before.quiet) {
    before.quiet = player.quiet;
    out.push(player.quiet ? 'stop' : 'start');
  }
  if (player.quiet) return out;
  const values = player.values();
  for (const v of player.log.values) {
    const x = values[v.key];
    // One value alone cannot be missing on the bus: the last one stays.
    if (!isChannel(v.key) || x === null) continue;
    const text = x.toFixed(v.decimals);
    if (before[v.key] === text) continue;
    before[v.key] = text;
    out.push(`set ${v.key} ${text}`);
  }
  return out;
}

function openPort(port) {
  if (process.platform === 'win32') {
    if (!/^COM\d{1,3}$/i.test(port)) throw new Error('The port is COM and a number, as in --port=COM5.');
    execFileSync('mode.com', [`${port}:`, 'BAUD=115200', 'PARITY=n', 'DATA=8', 'STOP=1', 'DTR=off', 'RTS=off'], { stdio: 'ignore' });
    return openSync(`\\\\.\\${port}`, 'r+');
  }
  if (!port.startsWith('/dev/')) throw new Error('The port is a device, as in --port=/dev/ttyUSB0.');
  execFileSync('stty', [process.platform === 'darwin' ? '-f' : '-F', port, '115200', 'raw', '-echo'], { stdio: 'ignore' });
  return openSync(port, 'r+');
}

async function main(args) {
  const option = (name) => args.find((a) => a.startsWith(`--${name}=`))?.slice(name.length + 3);
  const file = args.find((a) => !a.startsWith('--'));
  if (!file) throw new Error('Usage: node tools/replay_log.mjs <file.mxlog> --port=COM5 [--speed=4] [--loop]');
  const log = openLog(file);
  const speed = speedOf(option('speed') ?? 1);
  const played = log.values.filter((v) => isChannel(v.key)).map((v) => v.key);
  const left = log.values.filter((v) => !isChannel(v.key)).map((v) => v.key);
  console.log(`Log ${log.info.id}: ${clockText(log.times.at(-1) - log.times[0])}, ${log.marks.length} marks. Plays ${played.join(', ') || 'nothing'}.`);
  if (left.length) console.log(`Not played: ${left.join(', ')}.`);
  if (!option('port') || !played.length) return;
  const port = openPort(option('port'));
  const say = (line) => writeSync(port, `${line}\n`);
  const player = new LogPlayer(log, { speed, begin: performance.now() + 1000, loop: args.includes('--loop') });
  const before = {};
  let shown = -1;
  let marked = 0;
  const end = () => {
    say('start');
    say('set off');
    closeSync(port);
    process.exit(0);
  };
  process.on('SIGINT', end);
  for (;;) {
    const now = performance.now();
    for (const ms of player.advance(now)) void ms;  // only the last one counts
    if (now >= player.begin) for (const line of linesFor(player, before)) say(line);
    if (player.ms < marked) marked = 0;
    for (const m of player.marks(marked, player.ms)) console.log(`${clockText(m.ms - log.times[0], true)}  ${m.text || 'Mark'}`);
    marked = player.ms;
    const at = Math.floor(player.ms / 10000);
    if (at !== shown) {
      shown = at;
      console.log(clockText(player.ms));
    }
    if (player.ended(now)) break;
    await new Promise((r) => { setTimeout(r, EVERY_MS); });
  }
  end();
}

if (isMain(import.meta.url)) main(process.argv.slice(2)).catch((e) => { console.error(e.message); process.exitCode = 1; });
