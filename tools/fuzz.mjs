// Gives everything that reads a file or a message broken input, for longer than the normal test run does, with several
// seeds side by side: test/test_fuzz (C++, built here with the checks of the compiler on) and test/js/fuzz.test.mjs.
//
//   node tools/fuzz.mjs [--rounds=50] [--seeds=4] [--first=1] [--jobs=4] [--only=native|js] [--libs=<folder>] [--build=<folder>]
//
// It needs g++ on the PATH, and ArduinoJson and Unity as `pio test -e native` fetches them (--libs: where, by default
// .pio/libdeps/native). A failure names its reader, the seed and the round: run that alone with FUZZ_READER, FUZZ_SEED
// and FUZZ_ONLY.

import { execFileSync, spawn } from 'node:child_process';
import { existsSync, mkdirSync, readdirSync, statSync, writeFileSync } from 'node:fs';
import { availableParallelism } from 'node:os';
import { basename, join } from 'node:path';
import { root } from './cli.mjs';

const options = { rounds: 50, seeds: 4, first: 1, jobs: Math.min(4, availableParallelism()), only: '', libs: join(root, '.pio/libdeps/native'), build: join(root, '.pio/fuzz') };
for (const arg of process.argv.slice(2)) {
  const [, name, value] = /^--(\w+)=(.*)$/.exec(arg) ?? [];
  if (!(name in options)) throw new Error(`Unknown option ${arg}`);
  options[name] = typeof options[name] === 'number' ? Number(value) : value;
}
mkdirSync(options.build, { recursive: true });

// Runs a program; its output comes back once it has ended.
function run(program, args, env = {}) {
  return new Promise((resolve) => {
    let output = '';
    const child = spawn(program, args, { env: { ...process.env, ...env }, cwd: root });
    child.stdout.on('data', (d) => { output += d; });
    child.stderr.on('data', (d) => { output += d; });
    child.on('error', (e) => resolve({ code: -1, output: output + e.message }));
    child.on('close', (code) => resolve({ code, output }));
  });
}

// At most `jobs` at a time.
async function inParallel(list, work) {
  const waiting = [...list];
  await Promise.all(Array.from({ length: options.jobs }, async () => {
    while (waiting.length > 0) await work(waiting.shift());
  }));
}

// Everything the compiler of this PC can check while the program runs.
function checks() {
  const probe = join(options.build, 'probe.cpp');
  writeFileSync(probe, 'int main() { return 0; }\n');
  const undefinedToo = ['-fsanitize=undefined', '-fsanitize=float-cast-overflow'];
  for (const flags of [
    ['-fsanitize=address', ...undefinedToo, '-fno-sanitize-recover=all'],
    [...undefinedToo, '-fsanitize-undefined-trap-on-error'],  // MinGW has no library for them
  ]) {
    try {
      execFileSync('g++', [...flags, probe, '-o', join(options.build, 'probe')], { stdio: 'ignore' });
      return flags;
    } catch { /* the next */ }
  }
  return [];
}

async function buildNative() {
  const flags = ['-std=c++17', '-g', '-O1', '-Wall', '-Wextra', '-DUNITY_INCLUDE_DOUBLE', '-DUNITY_DOUBLE_PRECISION=1e-9',
    '-D_GLIBCXX_ASSERTIONS', '-D_GLIBCXX_DEBUG', ...checks(),
    '-Ilib/dashcore/src', `-I${join(options.libs, 'ArduinoJson/src')}`, `-I${join(options.libs, 'Unity/src')}`];
  const files = (dir, type) => readdirSync(join(root, dir), { recursive: true }).filter((f) => f.endsWith(type)).map((f) => join(root, dir, f));
  const newestHeader = Math.max(...[...files('lib/dashcore/src', '.h'), ...files('test/support', '.h')].map((f) => statSync(f).mtimeMs));
  const sources = [...files('lib/dashcore/src', '.cpp'), ...files('test/test_fuzz', '.cpp'), join(options.libs, 'Unity/src/unity.c')];
  const objects = [];
  let failed = '';
  await inParallel(sources, async (source) => {
    const object = join(options.build, `${basename(source)}.o`);
    objects.push(object);
    if (existsSync(object) && statSync(object).mtimeMs > Math.max(newestHeader, statSync(source).mtimeMs)) return;
    const { code, output } = await run('g++', [...(source.endsWith('.c') ? ['-x', 'c++', '-fpermissive', '-w'] : []), ...flags, '-c', source, '-o', object]);
    if (output) console.log(output);
    if (code !== 0) failed = source;
  });
  if (failed) throw new Error(`${failed} does not compile`);
  const program = join(options.build, process.platform === 'win32' ? 'fuzz.exe' : 'fuzz');
  const { code, output } = await run('g++', [...flags, ...objects, '-o', program]);
  if (code !== 0) throw new Error(output);
  return program;
}

const runs = [];
for (let i = 0; i < options.seeds; ++i) {
  const seed = String(options.first + i);
  if (options.only !== 'js') runs.push({ name: `C++, seed ${seed}`, seed, native: true });
  if (options.only !== 'native') runs.push({ name: `JavaScript, seed ${seed}`, seed, native: false });
}
const program = options.only === 'js' ? '' : await buildNative();
let failures = 0;
const started = Date.now();
await inParallel(runs, async ({ name, seed, native }) => {
  const env = { FUZZ_ROUNDS: String(options.rounds), FUZZ_SEED: seed };
  const { code, output } = native ? await run(program, [], env) : await run(process.execPath, [join(root, 'test/js/fuzz.test.mjs')], env);
  if (code !== 0) ++failures;
  console.log(`\n== ${name}: ${code === 0 ? 'nothing found' : `FAILED (${code})`}, after ${Math.round((Date.now() - started) / 1000)} s\n${output.trim()}`);
});
console.log(`\n${runs.length} runs, ${failures} failed`);
process.exitCode = failures > 0 ? 1 : 0;
