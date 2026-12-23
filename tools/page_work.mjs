// Tries to lose work on the web page, in real browsers: the back button, a reload, the connection that goes, two taps on Save,
// an answer that does not arrive, two phones at once. What was typed has to be there afterwards, or saved, and never by halves.
//
//   set PLAYWRIGHT=<folder with node_modules/playwright>       (outside the repository; the page itself has no packages)
//   node tools/page_work.mjs [--browsers=chromium,webkit,firefox]
//
// With a mock dashboard of its own for every browser.

import { spawn } from 'node:child_process';
import { createRequire } from 'node:module';
import { join } from 'node:path';
import { root } from './cli.mjs';

const args = Object.fromEntries(process.argv.slice(2).map((a) => a.replace(/^--/, '').split('=')).map(([k, v]) => [k, v ?? true]));
const playwright = createRequire(join(process.env.PLAYWRIGHT || '.', 'package.json'))('playwright');
const CASES = [];
const test = (name, run) => CASES.push({ name, run });

async function start() {
  const child = spawn(process.execPath, [join(root, 'tools', 'mock_server.mjs'), '0'], { stdio: ['ignore', 'pipe', 'inherit'] });
  const url = await new Promise((resolve) => child.stdout.on('data', (d) => { const m = /http:\/\/localhost:\d+\//.exec(d); if (m) resolve(m[0]); }));
  return { url, stop: () => child.kill() };
}

// A phone: `puts` are the changes of the settings that it sent.
async function phone(browser, dash, tab = 'display') {
  const context = await browser.newContext({ viewport: { width: 393, height: 852 }, hasTouch: true });
  const page = await context.newPage();
  page.setDefaultTimeout(8000);
  page.puts = [];
  page.on('request', (r) => { if (r.method() === 'PUT') page.puts.push(new URL(r.url()).pathname); });
  page.on('dialog', (d) => d.accept());  // the browser's own "leave this page?"
  await page.goto(`${dash.url}#/${tab}`);
  await page.waitForFunction(() => document.querySelector('#view')?.children.length > 1);
  return page;
}

const box = (page, name) => page.locator(`input[type=checkbox][aria-label="Show ${name}"]`);
async function toggle(page, name) {  // one of the values on the Display tab
  const el = box(page, name);
  await el.waitFor({ state: 'attached' });
  const before = await el.isChecked();
  await el.evaluate((e) => e.click());
  return !before;
}
const bar = (page) => page.locator('.savebar');
const save = (page) => bar(page).getByRole('button', { name: 'Save' });
const saved = async (dash, page, name) => {  // what the dashboard has
  await page.waitForTimeout(100);
  const { config } = await (await fetch(`${dash.url}api/screen`)).json();
  return JSON.stringify(config);
};
const is = (what, ok) => { if (!ok) throw new Error(what); };
const unsaved = async (page, name, want) => {
  await bar(page).waitFor({ state: 'visible', timeout: 5000 });
  is(`the change of ${name} is gone`, await box(page, name).isChecked() === want);
};

test('to another tab and back with the back button', async ({ dash, open }) => {
  const page = await open();
  const want = await toggle(page, 'Gear');
  await unsaved(page, 'Gear', want);
  await page.evaluate(() => { location.hash = '#/logs'; });
  await page.waitForTimeout(400);
  await page.goBack();
  await unsaved(page, 'Gear', want);
  is('it was saved without asking', page.puts.length === 0);
});

test('a reload', async ({ open }) => {
  const page = await open();
  const want = await toggle(page, 'Gear');
  await page.reload();
  await unsaved(page, 'Gear', want);
});

test('no connection when Save is tapped, and later there is', async ({ dash, open }) => {
  const page = await open();
  const want = await toggle(page, 'Gear');
  const before = await saved(dash, page);
  await page.route('**/api/**', (r) => r.abort());
  await save(page).click();
  await page.locator('.toast').first().waitFor({ timeout: 25000 });
  is(`it says nothing useful: ${await page.locator('.toast').first().textContent()}`, /dashboard/i.test(await page.locator('.toast').first().textContent()));
  await unsaved(page, 'Gear', want);
  is('something was stored', await saved(dash, page) === before);
  await page.unroute('**/api/**');
  await save(page).click();
  await bar(page).waitFor({ state: 'hidden', timeout: 8000 });
  is('it was not stored', await saved(dash, page) !== before);
});

test('two quick taps on Save', async ({ dash, open }) => {
  const page = await open();
  await toggle(page, 'Gear');
  await page.evaluate(() => { const b = [...document.querySelectorAll('.savebar button')].find((x) => x.textContent === 'Save'); b.click(); b.click(); });
  await bar(page).waitFor({ state: 'hidden', timeout: 8000 });
  is(`it was sent ${page.puts.length} times`, page.puts.length === 1);
});

test('the answer to Save gets lost', async ({ dash, open }) => {
  const page = await open();
  await toggle(page, 'Gear');
  const before = await saved(dash, page);
  await page.route('**/api/screen', async (r) => {
    if (r.request().method() !== 'PUT') return r.continue();
    await r.fetch();
    return r.abort();
  });
  await save(page).click();
  await page.locator('.toast').first().waitFor({ timeout: 25000 });
  await page.unroute('**/api/screen');
  const now = await saved(dash, page);
  is('it was not stored', now !== before);
  await page.reload();
  await page.waitForTimeout(1200);
  if (await bar(page).isVisible()) {  // it did not know; saving once more has to work
    await save(page).click();
    await page.waitForTimeout(800);
    is(`it cannot be saved any more: ${await page.locator('.toast').allTextContents()}`, !(await bar(page).isVisible()));
  }
  is('something else is stored now', await saved(dash, page) === now);
});

test('a reload in the middle of Save', async ({ dash, open }) => {
  const page = await open();
  const want = await toggle(page, 'Gear');
  const before = await saved(dash, page);
  await page.route('**/api/screen', async (r) => {
    if (r.request().method() === 'PUT') await new Promise((ok) => { setTimeout(ok, 700); });
    return r.continue().catch(() => {});
  });
  await save(page).click();
  await page.waitForTimeout(200);
  await page.reload();
  await page.waitForTimeout(1500);
  const kept = await bar(page).isVisible(), stored = await saved(dash, page) !== before;
  is('the change is neither stored nor kept', kept || stored);
  if (kept) is('the change is gone', await box(page, 'Gear').isChecked() === want);
});

test('two phones change something else', async ({ dash, open }) => {
  const a = await open(), b = await open();
  await toggle(b, 'Gear');
  await b.route('**/ws', (r) => r.abort());
  await toggle(a, 'Speed');
  await save(a).click();
  await bar(a).waitFor({ state: 'hidden', timeout: 8000 });
  const ofA = await saved(dash, a);
  await save(b).click();
  await b.waitForTimeout(1500);
  if (b.puts.length) throw new Error('the second phone wrote over the first without asking');
  is('what the first phone saved is gone', await saved(dash, a) === ofA);
  is('the change of the second phone is gone', await bar(b).isVisible());
});

let failed = 0;
for (const which of String(args.browsers || 'chromium,webkit,firefox').split(',')) {
  const browser = await playwright[which].launch();
  await Promise.all(CASES.map(async (c) => {
    const dash = await start();
    const pages = [];
    const open = async (tab) => { const p = await phone(browser, dash, tab); pages.push(p); return p; };
    try {
      await c.run({ dash, open });
      console.log(`PASS  ${which}: ${c.name}`);
    } catch (e) {
      failed += 1;
      console.log(`FAIL  ${which}: ${c.name}: ${e.message.split('\n')[0]}`);
    } finally {
      for (const p of pages) await p.context().close().catch(() => {});
      dash.stop();
    }
  }));
  await browser.close();
}
console.log(failed ? `FAIL  ${failed} of the ways to lose work` : 'PASS  no work was lost');
process.exitCode = failed ? 1 : 0;
