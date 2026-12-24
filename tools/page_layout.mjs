// Looks at the web page in real browsers, at every width: does anything stick out to the side, is a text cut off, is a
// button too small for a finger or under something else, does a field make an iPhone zoom in?
//
//   set PLAYWRIGHT=<folder with node_modules/playwright>       (outside the repository; the page itself has no packages)
//   node tools/page_layout.mjs [--browsers=chromium,webkit,firefox] [--widths=320,360,...] [--tabs=live,...] [--dialogs]
//        [--large] [--landscape] [--notch=<px>] [--shots=<folder>] [--url=http://<dashboard>/]
//
// Without --url it starts its own mock dashboard. --dialogs presses every button and looks at each window that opens, two
// deep. --large: large letters (a browser's letter size of 24 instead of 16). --notch: as an iPhone on its side, with so much room to
// the left and the right that nothing may be in (only Chromium can do that; with --landscape). --shots keeps a picture of everything that it
// looked at, to look at with your own eyes: what this script finds is only what can be measured.

import { spawn } from 'node:child_process';
import { mkdir } from 'node:fs/promises';
import { createRequire } from 'node:module';
import { join } from 'node:path';
import { root } from './cli.mjs';

const TABS = ['live', 'display', 'logs', 'can', 'profiles', 'network', 'update'];
// 240: a phone of 360 with everything set 1.5 times as large, as Chrome on Android does it.
const WIDTHS = { 240: 533, 320: 568, 360: 800, 375: 667, 390: 844, 412: 915, 430: 932, 768: 1024, 1024: 768, 1440: 900 };

const args = Object.fromEntries(process.argv.slice(2).map((a) => a.replace(/^--/, '').split('=')).map(([k, v]) => [k, v ?? true]));
const list = (v, all) => (v ? String(v).split(',') : all);
const widths = list(args.widths, Object.keys(WIDTHS)).map(Number);
const tabs = list(args.tabs, TABS);
const playwright = createRequire(join(process.env.PLAYWRIGHT || '.', 'package.json'))('playwright');

// Runs in the page: what is wrong with what is shown now, inside `scope` (a selector).
function audit({ scope, touch, notch }) {
  const out = [];
  const box = document.querySelector(scope) || document.body;
  const wide = document.documentElement.clientWidth;
  const name = (el) => {
    const text = (el.getAttribute('aria-label') || el.textContent || el.value || '').trim().replace(/\s+/g, ' ').slice(0, 40);
    return `${el.tagName.toLowerCase()}${el.className && typeof el.className === 'string' ? `.${el.className.trim().split(/\s+/).join('.')}` : ''} "${text}"`;
  };
  const shown = (el) => {
    const r = el.getBoundingClientRect();
    return r.width > 0 && r.height > 0 && getComputedStyle(el).visibility !== 'hidden' && (!el.checkVisibility || el.checkVisibility());
  };
  const scrolls = (el) => {  // is it in something that scrolls to the side by itself?
    for (let p = el.parentElement; p && p !== document.body; p = p.parentElement) {
      if (['auto', 'scroll', 'hidden', 'clip'].includes(getComputedStyle(p).overflowX)) return true;
    }
    return false;
  };
  if (document.documentElement.scrollWidth > wide + 1) out.push(['scrolls sideways', `${document.documentElement.scrollWidth} > ${wide}`]);
  for (const el of box.querySelectorAll('*')) {
    if (el.closest('svg') || !shown(el)) continue;
    const r = el.getBoundingClientRect();
    if ((r.right > wide + 1 || r.left < -1) && !scrolls(el)) out.push(['sticks out', `${name(el)} ${Math.round(r.left)}..${Math.round(r.right)}`]);
    const css = getComputedStyle(el);
    const ownText = [...el.childNodes].some((n) => n.nodeType === 3 && n.textContent.trim());
    if (notch && (ownText || el.matches('button, input, select, a')) && (r.left < notch - 0.5 || r.right > wide - notch + 0.5) && !scrolls(el)) {
      out.push(['under the notch', `${name(el)} ${Math.round(r.left)}..${Math.round(r.right)}`]);
    }
    if (ownText && el.scrollWidth > el.clientWidth + 1 && el.clientWidth > 0 && css.overflowX !== 'visible' && css.overflowX !== 'auto' && css.overflowX !== 'scroll') {
      out.push([css.textOverflow === 'ellipsis' ? 'shortened' : 'cut off', `${name(el)} ${el.scrollWidth} > ${el.clientWidth}`]);
    }
    if (ownText && el.scrollWidth > el.clientWidth + 1 && el.clientWidth > 0 && css.overflowX === 'visible' && css.display !== 'inline') {
      out.push(['text over its edge', `${name(el)} ${el.scrollWidth} > ${el.clientWidth}`]);
    }
  }
  const fields = 'button, a[href], input, select, textarea, summary, [role="button"], [role="switch"]';
  for (const el of box.querySelectorAll(fields)) {
    if (!shown(el) || el.disabled || el.closest('svg')) continue;
    // A switch or a check box counts with the line that it is in: a tap anywhere on that does it.
    const hit = el.matches('input[type="checkbox"], input[type="radio"]') && el.closest('label') ? el.closest('label') : el;
    const r = hit.getBoundingClientRect();
    if (touch && (r.height < 43.5 || r.width < (el.closest('.tabbar') ? 32 : 43.5))) out.push(['small', `${name(el)} ${Math.round(r.width)}x${Math.round(r.height)}`]);
    if (touch && el.matches('input:not([type="checkbox"]):not([type="radio"]):not([type="range"]):not([type="color"]):not([type="file"]), select, textarea') &&
        parseFloat(getComputedStyle(el).fontSize) < 16) out.push(['zooms in', `${name(el)} ${getComputedStyle(el).fontSize}`]);
    el.scrollIntoView({ block: 'center', inline: 'center' });
    const s = el.getBoundingClientRect();
    const x = s.left + s.width / 2, y = s.top + s.height / 2;
    const top = document.elementFromPoint(x, y);
    if (top && top !== el && !el.contains(top) && !top.contains(el)) {
      const label = el.closest('label');
      // A message lies there for a moment, and a tap takes it away.
      if (!(label && label.contains(top)) && !top.closest('.toast')) out.push(['covered', `${name(el)} by ${name(top)}`]);
    }
  }
  return out;
}

const found = new Map();  // kind and what: where
let looked = 0;

async function look(page, where, scope, touch) {
  looked += 1;
  for (const [kind, what] of await page.evaluate(audit, { scope, touch, notch: Number(args.notch || 0) })) {
    const key = `${kind}: ${what.replace(/\d+/g, '#')}`;
    if (!found.has(key)) found.set(key, { kind, what, where: [] });
    found.get(key).where.push(where);
  }
  if (args.shots) await page.screenshot({ path: join(String(args.shots), `${where.replace(/[^\w-]+/g, '_')}.png`), fullPage: scope === '#view' }).catch(() => {});
}

const settle = async (page) => {
  await page.waitForLoadState('load');
  await page.waitForFunction(() => document.querySelector('#view')?.children.length > 0, null, { timeout: 15000 });
  await page.waitForTimeout(350);
};

const openAll = async (page) => {
  await page.evaluate(() => { for (const d of document.querySelectorAll('#view details')) d.open = true; });
  await page.waitForTimeout(250);  // their arrows turn
};

// Presses each button of the tab, and in each window that comes up looks and presses once more.
async function dialogs(page, url, tab, where, touch) {
  const NOT = /^(Restart|Erase|Log out|Reload)/;
  const buttons = async (scope) => page.$$eval(`${scope} button, ${scope} summary`, (all) => all.map((b, i) => ({ i, text: (b.getAttribute('aria-label') || b.textContent).trim().replace(/\s+/g, ' ').slice(0, 30), ok: !b.disabled && b.getBoundingClientRect().height > 0 })));
  const fresh = async () => {
    await page.goto('about:blank');
    await page.goto(`${url}#/${tab}`);
    await page.evaluate(() => sessionStorage.clear());
    await page.reload();
    await settle(page);
    await openAll(page);
  };
  await fresh();
  const seen = new Set();
  for (const b of await buttons('#view')) {
    if (!b.ok || NOT.test(b.text) || seen.has(b.text)) continue;
    seen.add(b.text);
    const press = async () => {
      await page.evaluate(([scope, i]) => document.querySelectorAll(scope)[i]?.click(), ['#view button, #view summary', b.i]);
      await page.waitForTimeout(200);
    };
    await press();
    if (!(await page.$('.overlay'))) {  // it did something on the tab itself
      await look(page, `${where} [${b.text}]`, '#view', touch);
      await fresh();
      continue;
    }
    await look(page, `${where} [${b.text}]`, '.overlay', touch);
    const inner = await buttons('.overlay');
    const again = new Set();
    for (const c of inner.slice(0, 24)) {
      if (!c.ok || again.has(c.text) || NOT.test(c.text)) continue;
      again.add(c.text);
      await page.evaluate((i) => document.querySelectorAll('.overlay button, .overlay summary')[i]?.click(), c.i);
      await page.waitForTimeout(150);
      if (await page.$('.overlay')) await look(page, `${where} [${b.text}] [${c.text}]`, '.overlay:last-of-type', touch);
      await fresh();
      await press();
      if (!(await page.$('.overlay'))) break;
    }
    await fresh();
  }
}

async function start() {
  if (args.url) return { url: String(args.url), stop() {} };
  const child = spawn(process.execPath, [join(root, 'tools', 'mock_server.mjs'), '0'], { stdio: ['ignore', 'pipe', 'inherit'] });
  const url = await new Promise((resolve) => child.stdout.on('data', (d) => { const m = /http:\/\/localhost:\d+\//.exec(d); if (m) resolve(m[0]); }));
  return { url, stop: () => child.kill() };
}

if (args.shots) await mkdir(String(args.shots), { recursive: true });
const dash = await start();
try {
  for (const which of list(args.browsers, ['chromium', 'webkit', 'firefox'])) {
    const browser = await playwright[which].launch(!args.large ? {} : {
      chromium: { args: ['--blink-settings=defaultFontSize=24'] }, firefox: { firefoxUserPrefs: { 'font.size.variable.x-western': 24, 'font.size.monospace.x-western': 24 } },
    }[which]);
    await Promise.all(widths.map(async (w) => {
      const h = WIDTHS[w] || 800;
      const touch = w < 1024;
      const size = args.landscape ? { width: h, height: w } : { width: w, height: h };
      const context = await browser.newContext({ viewport: size, deviceScaleFactor: args.shots ? 2 : 1, hasTouch: touch, ...(which === 'firefox' ? {} : { isMobile: touch }) });
      const page = await context.newPage();
      if (args.notch && which === 'chromium') {
        const side = Number(args.notch);
        await (await context.newCDPSession(page)).send('Emulation.setSafeAreaInsetsOverride', { insets: { top: 0, left: side, right: side, bottom: 21 } });
      }
      const errors = [];
      page.on('pageerror', (e) => errors.push(e.message));
      if (args.large && which === 'webkit') await page.addInitScript(() => document.addEventListener('DOMContentLoaded', () => { document.documentElement.style.fontSize = '24px'; }));
      for (const tab of tabs) {
        const where = `${which} ${size.width}x${size.height}${args.large ? ' large' : ''} ${tab}`;
        await page.goto('about:blank');
        await page.goto(`${dash.url}#/${tab}`);
        await settle(page);
        await look(page, where, '#view', touch);
        await openAll(page);
        await look(page, `${where} open`, 'body', touch);
        if (args.dialogs) await dialogs(page, dash.url, tab, where, touch);
      }
      for (const e of new Set(errors)) found.set(`error ${e} ${w}`, { kind: 'error', what: e, where: [`${which} ${w}`] });
      await context.close();
    }));
    await browser.close();
  }
} finally {
  dash.stop();
}

const order = ['error', 'scrolls sideways', 'sticks out', 'under the notch', 'cut off', 'text over its edge', 'covered', 'zooms in', 'small', 'shortened'];
const all = [...found.values()].sort((a, b) => order.indexOf(a.kind) - order.indexOf(b.kind) || b.where.length - a.where.length);
for (const f of all) console.log(`${f.kind.padEnd(18)} ${f.what}\n${' '.repeat(19)}${f.where.length} times: ${f.where.slice(0, 3).join('; ')}`);
const bad = all.filter((f) => f.kind !== 'shortened').length;
console.log(`${bad ? 'FAIL' : 'PASS'}  ${looked} views looked at, ${bad} things wrong, ${all.length - bad} texts shortened with an ellipsis`);
process.exitCode = bad ? 1 : 0;
