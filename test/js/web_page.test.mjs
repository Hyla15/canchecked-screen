// The page as the firmware holds it (tools/web_page.py) and as the mock server does (tools/web_page.mjs): the same, with
// lists that are what JavaScript itself makes of the imports. And how its files are answered: never one of another version.

import assert from 'node:assert/strict';
import { execFileSync, spawnSync } from 'node:child_process';
import { createHash } from 'node:crypto';
import { appendFileSync, cpSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { after, before, test } from 'node:test';
import { fileURLToPath, pathToFileURL } from 'node:url';

import { root } from '../../tools/cli.mjs';
import { OLD_ADDRESSES, importsOf, neededBy, readPage, typeOf } from '../../tools/web_page.mjs';
import { startDashboard } from './mock_dashboard.mjs';

const WEB = join(root, 'web');
let page;
let folder;  // of a copy of web/, that a test may change
before(async () => {
  page = await readPage(WEB);
  folder = mkdtempSync(join(tmpdir(), 'dash-web-'));
});
after(() => rmSync(folder, { recursive: true, force: true }));

const copyOfWeb = (name) => {
  const web = join(folder, name);
  cpSync(WEB, web, { recursive: true });
  return web;
};
const index = () => page.files.get('/index.html').toString('utf8');
const preloaded = () => [...index().matchAll(/<link rel="modulepreload" href="\/v\/\w+([^"]+)">/g)].map((m) => m[1]);
const later = () => [...index().matchAll(/<meta name="later" content="([^"]+)">/g)].map((m) => m[1].split(',').map((step) => step.split(' ')));

test('the firmware build makes the same of web/', (t) => {
  // On Windows `python3` can be a program that only opens the shop.
  const python = ['python3', 'python'].find((p) => spawnSync(p, ['--version']).status === 0);
  if (!python && !process.env.CI) {
    t.skip('there is no Python here');
    return;
  }
  const made = JSON.parse(execFileSync(python, [join(root, 'tools/web_page.py'), WEB], { encoding: 'utf8', maxBuffer: 1e7 }));
  assert.equal(made.index, index());
  assert.equal(made.build, page.build);
  const files = Object.fromEntries([...page.files].map(([path, content]) => [path, [typeOf(path), createHash('sha256').update(content).digest('hex')]]));
  assert.deepEqual(made.files, files);
});

// { file: [what it imports] } of `entries` and all that they need, as node finds it when it loads them.
function importsByNode(entries) {
  const hooks = `import { writeSync } from 'node:fs';
    export async function resolve(name, context, next) {
      const to = await next(name, context);
      if (context.parentURL) writeSync(1, JSON.stringify([context.parentURL, to.url]) + '\\n');
      return to;
    }`;
  const start = `import { register } from 'node:module';
    register('data:text/javascript,' + encodeURIComponent(${JSON.stringify(hooks)}));
    for (const file of ${JSON.stringify(entries.map((e) => pathToFileURL(join(WEB, e)).href))}) await import(file).catch(() => {});  // without a browser
    process.exit(0);`;
  const out = execFileSync(process.execPath, ['--input-type=module', '-e', start], { encoding: 'utf8', maxBuffer: 1e7 });
  const found = new Map();
  const path = (url) => (url.startsWith('file:') ? fileURLToPath(url).slice(WEB.length).replaceAll('\\', '/') : '');
  for (const line of out.split('\n').filter(Boolean)) {
    const [from, to] = JSON.parse(line).map(path);
    if (page.files.has(from)) found.set(from, new Set([...(found.get(from) || []), to]));
  }
  return found;
}

test('the imports are those that JavaScript finds', () => {
  const tabs = later().map((steps) => steps.at(-1)[0]);
  const byNode = importsByNode(['/js/app.js', ...tabs]);
  assert.ok(byNode.size > 60, `${byNode.size} files that import something`);
  for (const path of page.files.keys()) {
    if (path.endsWith('.js')) assert.deepEqual(importsOf(page.files, path).sort(), [...(byNode.get(path) || [])].sort(), path);
  }
});

test('index.html names what the page starts with, and in steps what a tab needs besides', () => {
  assert.deepEqual(preloaded(), neededBy(page.files, '/js/app.js'));
  assert.ok(preloaded().length < 40, 'the first tab needs a small part of the page');
  const app = readFileSync(join(WEB, 'js/app.js'), 'utf8');
  const tabs = [...app.matchAll(/\{ id: '(\w+)',.* load: \(\) => import\('\.\/pages\/(\w+)\.js'\) \}/g)];
  assert.deepEqual(tabs.map((m) => m[2]), tabs.map((m) => m[1]), 'a tab is found by the name of its file (model/later.js)');
  assert.deepEqual(later().map((steps) => steps.at(-1)), tabs.map((m) => [`/js/pages/${m[1]}.js`]));
  for (const steps of later()) {
    const there = new Set(preloaded());
    for (const step of steps) {
      for (const file of step) {
        assert.ok(!there.has(file), `${file} once`);
        for (const needed of importsOf(page.files, file)) assert.ok(there.has(needed), `${needed} before ${file}`);
      }
      for (const file of step) there.add(file);
    }
  }
  const all = new Set([...preloaded(), ...later().flat(2)]);
  assert.deepEqual([...page.files.keys()].filter((f) => f.endsWith('.js') && !all.has(f)), [], 'no file is left out');
});

test('every address in index.html has the fingerprint in it, and nothing else changed', () => {
  const addresses = [...index().matchAll(/\b(?:href|src)="(\/[^"]+)"/g)].map((m) => m[1]);
  assert.ok(addresses.length > 20);
  for (const a of addresses) assert.ok(a.startsWith(`/v/${page.build}/`) && page.files.has(a.slice(`/v/${page.build}`.length)), a);
  const back = index().replace(/<(link rel="modulepreload"|meta name="later")[^>]*>\n/g, '').replaceAll(`/v/${page.build}/`, '/');
  assert.equal(back, readFileSync(join(WEB, 'index.html'), 'utf8'));
});

test('an import of a file that is not there, or that goes round, stops the build', async () => {
  const web = copyOfWeb('broken');
  const clock = join(web, 'js/model/clock.js');
  const was = readFileSync(clock, 'utf8');
  writeFileSync(clock, `import { x } from './nothing.js';\n${was}`);
  await assert.rejects(readPage(web), /web\/js\/model\/clock\.js imports \.\/nothing\.js, which is not there/);
  writeFileSync(clock, was);
  appendFileSync(join(web, 'js/store.js'), "export { mount } from './pages/logs.js';\n");
  await assert.rejects(readPage(web), /imports itself, by way of others/);
});

test('a file is only given to the page it belongs to', async () => {
  const web = copyOfWeb('updated');
  const dash = await startDashboard({ options: [`--web=${web}`] });
  const get = async (path, headers = {}) => {
    const res = await dash.real(dash.base + path, { redirect: 'manual', headers });
    return { status: res.status, keep: res.headers.get('cache-control'), to: res.headers.get('location'), etag: res.headers.get('etag'), text: await res.text() };
  };
  const NO_STORE = [404, 'no-store'];
  const answer = async (path) => {
    const { status, keep } = await get(path);
    return [status, keep];
  };
  try {
    const first = await get('/');
    const own = /\/v\/(\w+)\//.exec(first.text)[1];
    assert.equal(own, page.build);
    assert.deepEqual([first.status, first.keep], [200, 'no-cache']);
    assert.deepEqual(await get('/', { 'If-None-Match': first.etag }), { ...first, status: 304, text: '' });
    assert.deepEqual(await answer(`/v/${own}/js/api.js`), [200, 'public, max-age=31536000, immutable']);
    for (const path of ['/js/api.js', '/js/ui.js', '/v/js/api.js', `/v/${own}js/api.js`, `/v/${own}`, `/v/${own}/`, `/v/${own}/index.html`, `/v/${own}/js/nothing.js`, '/v/0123456789ab/js/api.js']) {
      assert.deepEqual(await answer(path), NO_STORE, path);
    }
    for (const path of OLD_ADDRESSES) {
      const old = await get(path);
      assert.deepEqual([old.status, old.keep, old.to], [302, 'no-store', `/v/${own}${path}`]);
    }

    appendFileSync(join(web, 'js/api.js'), '// changed\n');
    await dash.real(`${dash.base}/__restarted`, { method: 'POST' });
    const { firmware } = await (await dash.real(`${dash.base}/api/info`)).json();
    assert.notEqual(firmware.web, own);
    for (const path of ['/js/api.js', '/js/ui.js', '/css/app.css']) assert.deepEqual(await answer(`/v/${own}${path}`), NO_STORE, `the older ${path}`);
    assert.match((await get(`/v/${firmware.web}/js/api.js`)).text, /\/\/ changed\n$/);
    const second = await get('/', { 'If-None-Match': first.etag });
    assert.deepEqual([second.status, /\/v\/(\w+)\//.exec(second.text)[1]], [200, firmware.web]);
  } finally {
    dash.stop();
  }
});

test('the firmware has the same rules (src/web/server.cpp)', () => {
  const cpp = readFileSync(join(root, 'src/web/server.cpp'), 'utf8');
  const old = /bool isOldAddress\(.*?\) \{ return (.*?); \}/.exec(cpp)[1];
  assert.deepEqual([...old.matchAll(/path == "([^"]+)"/g)].map((m) => m[1]), OLD_ADDRESSES);
  assert.match(cpp, /index \? "no-cache" : "public, max-age=31536000, immutable"/);
});
