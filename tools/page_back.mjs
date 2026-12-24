// There and back through the web page, in a real browser: a backup that is saved, everything changed, and the backup put back; a page
// that is saved as a file with its picture and opened again; and files that are broken. What comes back has to be what it was.
//
//   set PLAYWRIGHT=<folder with node_modules/playwright>       (outside the repository; the page itself has no packages)
//   node tools/page_back.mjs [--url=http://<dashboard>/]
//
// Without --url it starts its own mock dashboard. On a real one it changes the settings, the profiles and the pictures: make a
// backup of the whole flash first. It puts back what it can, but a profile that it deleted comes back with the backup only.

import { spawn } from 'node:child_process';
import { createHash } from 'node:crypto';
import { readFileSync, rmSync, mkdtempSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { root } from './cli.mjs';
import { encodeAnimation } from '../web/js/model/boot_anim.js';

const args = Object.fromEntries(process.argv.slice(2).map((a) => a.replace(/^--/, '').split('=')).map(([k, v]) => [k, v ?? true]));
const { chromium } = createRequire(join(process.env.PLAYWRIGHT || '.', 'package.json'))('playwright');
const child = args.url ? null : spawn(process.execPath, [join(root, 'tools', 'mock_server.mjs'), '0'], { stdio: ['ignore', 'pipe', 'inherit'] });
const url = args.url ? String(args.url) : await new Promise((resolve) => child.stdout.on('data', (d) => { const m = /http:\/\/localhost:\d+\//.exec(d); if (m) resolve(m[0]); }));
const folder = mkdtempSync(join(tmpdir(), 'page_back_'));
const browser = await chromium.launch();
const page = await (await browser.newContext({ viewport: { width: 393, height: 852 }, hasTouch: true })).newPage();
page.setDefaultTimeout(60000);
const SLOW = { timeout: 300000 };  // a picture of 2 MB takes half a minute
let failed = 0;
const report = (ok, text) => { failed += ok ? 0 : 1; console.log(`${ok ? 'PASS' : 'FAIL'}  ${text}`); };

// ---- the dashboard itself -------------------------------------------------------------------------

const FILES = ['profile.json', 'mapping.json', 'signals.json', 'source.dbc'];
const get = (path) => fetch(url + path);
const json = async (path) => (await get(path)).json();
const send = async (method, path, body) => {
  const bytes = body instanceof Uint8Array;
  const res = await fetch(url + path, { method, headers: { 'Content-Type': bytes ? 'application/octet-stream' : 'application/json' }, body: body === undefined || bytes ? body : JSON.stringify(body) });
  if (!res.ok) throw new Error(`${method} ${path}: ${res.status} ${await res.text()}`);
  return res;
};
const sha = async (res) => (res.ok ? createHash('sha256').update(new Uint8Array(await res.arrayBuffer())).digest('hex').slice(0, 16) : null);
const sorted = (v) => (Array.isArray(v) ? v.map(sorted) : v && typeof v === 'object' ? Object.fromEntries(Object.keys(v).sort().map((k) => [k, sorted(v[k])])) : v);

// Everything that a backup holds, piece by piece: { name: text }.
async function everything() {
  const all = {};
  const list = await json('api/profiles');
  all['active profile'] = list.active;
  for (const p of list.profiles) {
    for (const name of FILES) {
      const path = `api/profiles/file?id=${p.id}&name=${name}`;
      all[`${p.id}/${name}`] = name.endsWith('.json') ? JSON.stringify(sorted(await json(path))) : await sha(await get(path));
    }
  }
  const { config } = await json('api/screen');
  for (const [k, v] of Object.entries(config)) all[`screen: ${k}`] = JSON.stringify(sorted(v));
  const { brightness, rotation, motion, hot } = await json('api/device');
  Object.assign(all, { brightness: String(brightness), rotation: String(rotation), motion: JSON.stringify(motion?.turn), hot: JSON.stringify(hot && { dim: hot.dim, limitC: hot.limitC }) });
  return all;
}
const differences = (a, b) => [...new Set([...Object.keys(a), ...Object.keys(b)])].filter((k) => a[k] !== b[k]);

// ---- the page ----------------------------------------------------------------------------------------

async function open(tab) {
  await page.goto(`${url}#/${tab}`);
  await page.reload();
  await page.waitForFunction(() => document.querySelector('#view')?.children.length > 1);
  await page.evaluate(() => { window.toasts = []; new MutationObserver((l) => l.forEach((m) => m.addedNodes.forEach((n) => window.toasts.push(n.textContent)))).observe(document.getElementById('toasts'), { childList: true }); });
}
const button = (name) => page.getByRole('button', { name, exact: true });
const toast = (text) => page.waitForFunction((t) => window.toasts.find((x) => x.includes(t)), text, SLOW).then((h) => h.jsonValue());
async function download(name) {
  const [file] = await Promise.all([page.waitForEvent('download', SLOW), button(name).first().click()]);
  const to = join(folder, file.suggestedFilename());
  await file.saveAs(to);
  return to;
}
async function choose(name, file) {
  const [chooser] = await Promise.all([page.waitForEvent('filechooser'), button(name).click()]);
  await chooser.setFiles(file);
}

try {
  // ---- a backup ----
  await open('update');
  const before = await everything();
  const backup = await download('Save a backup');
  await toast('Saved as a file');
  const { config } = await json('api/screen');
  const changed = structuredClone(config);
  changed.pages = [{ layout: 'grid', assign: 'auto', settings: {} }];
  changed.activePage = 0;
  changed.values = changed.values.slice(0, 2).map((v) => ({ key: v.key, label: 'changed' }));
  changed.refresh = config.refresh === 9 ? 8 : 9;
  delete changed.rules;
  await send('PUT', 'api/screen', changed);
  const list = await json('api/profiles');
  const other = list.profiles.find((p) => p.id !== list.active && !p.problem);
  if (other) {
    await send('POST', 'api/profiles/active', { id: other.id });
    await send('DELETE', `api/profiles?id=${list.active}`);
  }
  await send('PUT', 'api/device', { brightness: 5 });
  const away = differences(before, await everything());

  const whole = readFileSync(backup);
  const broken = { half: whole.subarray(0, whole.length >> 1), 'a page file': Buffer.from('{"format":"canchecked-page","version":1}'), nothing: Buffer.alloc(0), text: Buffer.from('hello') };
  const now = await everything();
  for (const [name, bytes] of Object.entries(broken)) {
    const file = join(folder, 'broken.json');
    writeFileSync(file, bytes);
    await page.evaluate(() => { window.toasts.length = 0; });
    await choose('Put a backup back', file);
    const said = await toast('Nothing was changed.');
    report(!differences(now, await everything()).length, `a broken backup (${name}) changes nothing: "${said}"`);
  }

  await choose('Put a backup back', backup);
  await page.locator('.overlay').getByRole('button', { name: 'Put it back' }).click();
  await page.getByText('The backup is back').first().waitFor(SLOW);
  const left = differences(before, await everything());
  report(away.length > 8 && !left.length, `a backup of ${Math.round(whole.length / 1024)} KB, ${away.length} things changed, put back: ${left.length ? `other than before: ${left.join(', ')}` : 'all as it was'}`);
  report(!/ssid|password/i.test(whole.toString('utf8').replace(/"(comment|name|label)":"[^"]*"/g, '')), 'no network name or password in the backup');

  // ---- a page as a file ----
  const screen = (await json('api/screen')).config;
  let index = screen.pages.findIndex((p) => ['picture', 'gif'].includes(p.background?.type));
  let own = null;
  if (index < 0) {  // none with a picture: one gets it for the time of this
    index = 0;
    own = '31';
    await send('PUT', `api/background/${own}`, encodeAnimation({ width: 64, height: 64, frameMs: 100, frames: [new Array(4096).fill(0xF800)] }));
    const shown = structuredClone(screen);
    shown.pages[0].background = { type: 'picture', file: own };
    await send('PUT', 'api/screen', shown);
  }
  const start = (await json('api/screen')).config;
  const there = (await json('api/background')).files.map((f) => f.id);
  await open('display');
  await page.locator('.card', { hasText: 'Pages' }).first().getByRole('button', { name: new RegExp(`^Page ${index + 1}`) }).first().click();
  await page.getByRole('heading', { name: `Page ${index + 1}`, exact: true }).waitFor();
  const pageFile = await download('Save as a file');
  await choose('Open a page from a file…', pageFile);
  await page.locator('.overlay').getByRole('button', { name: 'Open', exact: true }).click();
  const added = await toast('is the page from the file');
  await page.locator('.savebar').getByRole('button', { name: 'Save' }).click();
  await toast('Saved.');
  const after = (await json('api/screen')).config;
  const was = start.pages[index];
  const came = after.pages.at(-1);
  // A page that fills itself goes along with the values that it shows now.
  const filled = was.assign === 'auto' && Array.isArray(came.assign) ? { assign: 'auto' } : {};
  const same = JSON.stringify(sorted({ ...came, ...filled, background: { ...came.background, file: '' }, saved: undefined })) === JSON.stringify(sorted({ ...was, background: { ...was.background, file: '' }, saved: undefined }));
  const pictures = [await sha(await get(`api/background/${was.background.file}`)), await sha(await get(`api/background/${came.background?.file}`))];
  report(after.pages.length === start.pages.length + 1 && same, `a page as a file of ${Math.round(readFileSync(pageFile).length / 1024)} KB, opened again: ${same ? 'the same page' : `another page: ${JSON.stringify(came)} instead of ${JSON.stringify(was)}`} ("${added}")`);
  report(pictures[0] && pictures[0] === pictures[1] && came.background.file !== was.background.file, `its picture is the same, in a place of its own (${was.background.file} and ${came.background?.file})`);
  report(!differences(Object.fromEntries(start.pages.map((p, i) => [i, JSON.stringify(sorted(p))])), Object.fromEntries(after.pages.slice(0, -1).map((p, i) => [i, JSON.stringify(sorted(p))]))).length, 'the other pages did not change');

  // ---- as it was ----
  await send('PUT', 'api/screen', screen);
  for (const f of (await json('api/background')).files) if (!there.includes(f.id) || f.id === own) await send('DELETE', `api/background/${f.id}`);
  const end = differences(before, await everything());
  report(!end.length, `at the end all is as it was${end.length ? `, but for ${end.join(', ')}` : ''}`);
} catch (e) {
  report(false, `stopped: ${e.message.split('\n')[0]} (messages: ${JSON.stringify(await page.evaluate(() => window.toasts).catch(() => []))})`);
} finally {
  await browser.close();
  if (child) child.kill();
  rmSync(folder, { recursive: true, force: true });
}
process.exit(failed ? 1 : 0);
