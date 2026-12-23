// How smooth the web page is on a slow phone: how long each tap, drag and scroll takes until the screen shows something,
// what jumps while a tab loads, and whether the page gets heavier while it stays open.
//
//   set PLAYWRIGHT=<folder with node_modules/playwright>       (outside the repository; the page itself has no packages)
//   node tools/page_smooth.mjs [--cpu=4] [--url=http://<dashboard>/] [--open=<minutes>] [--sniffer=<minutes>]
//
// Without --url it starts its own mock dashboard, with values that change ten times a second. --open: only that, Live open for so
// long, with what the page uses every minute. --sniffer: the same for the sniffer, with a tap on a row and a word in the filter
// every minute. With the simulator's `crowd <ids>` on the bus of a real dashboard it also looks whether the bytes are right: those
// of the crowd count on (Engine::sendCrowd), so each of its IDs has its own place in the count.

import { spawn } from 'node:child_process';
import { createRequire } from 'node:module';
import { join } from 'node:path';
import { root } from './cli.mjs';
import { logEncoder, logFileStart } from '../web/js/model/log_file.js';

const args = Object.fromEntries(process.argv.slice(2).map((a) => a.replace(/^--/, '').split('=')).map(([k, v]) => [k, v ?? true]));
const { chromium } = createRequire(join(process.env.PLAYWRIGHT || '.', 'package.json'))('playwright');
const MOST_MS = 100;  // what a person still feels as at once
const cpu = Number(args.cpu || 4);

const child = args.url ? null : spawn(process.execPath, [join(root, 'tools', 'mock_server.mjs'), '0'], { stdio: ['ignore', 'pipe', 'inherit'] });
const url = args.url ? String(args.url) : await new Promise((resolve) => child.stdout.on('data', (d) => { const m = /http:\/\/localhost:\d+\//.exec(d); if (m) resolve(m[0]); }));
const browser = await chromium.launch({ args: ['--js-flags=--expose-gc'] });
const context = await browser.newContext({ viewport: { width: 393, height: 852 }, hasTouch: true, isMobile: true });
const page = await context.newPage();
page.setDefaultTimeout(20000);
const cdp = await context.newCDPSession(page);

// In the page: every input with the time until the next picture, every shift that no input caused, every long piece of work.
await page.addInitScript(() => {
  window.seen = { taps: [], shifts: 0, shifted: [], long: [] };
  let tapped = -1e9;
  const watch = (type, more, add) => new PerformanceObserver((l) => l.getEntries().forEach(add)).observe({ type, buffered: true, ...more });
  watch('event', { durationThreshold: 16 }, (e) => { if (e.interactionId || /pointer|touch|click|input|change/.test(e.name)) window.seen.taps.push([e.name, e.duration, (e.target?.getAttribute?.('aria-label') || e.target?.textContent || '').trim().slice(0, 30)]); });
  for (const type of ['pointerup', 'keydown']) addEventListener(type, (e) => { tapped = e.timeStamp; }, { capture: true, passive: true });
  watch('layout-shift', {}, (e) => {
    if (e.startTime - tapped < 150) return;  // what the tap itself changes
    window.seen.shifts += e.value;
    if (e.value > 0.01) window.seen.shifted.push(e.sources.map((s) => (s.node?.className || s.node?.parentElement?.className || s.node?.nodeName || '?')).slice(0, 3).join(' + '));
  });
  watch('longtask', {}, (e) => window.seen.long.push(Math.round(e.duration)));
});
const take = () => page.evaluate(() => { const s = window.seen; window.seen = { taps: [], shifts: 0, shifted: [], long: [] }; return s; });

let failed = 0;
function report(what, s, { shifts = false } = {}) {
  const worst = s.taps.reduce((a, b) => (b[1] > a[1] ? b : a), ['-', 0, '']);
  const bad = worst[1] > MOST_MS || (shifts && s.shifts > 0.1);
  failed += bad ? 1 : 0;
  console.log(`${bad ? 'FAIL' : 'PASS'}  ${what.padEnd(34)} slowest answer ${String(Math.round(worst[1])).padStart(4)} ms${worst[1] > 50 ? ` (${worst[0]} "${worst[2]}")` : ''}; longest work ${Math.max(0, ...s.long)} ms${shifts ? `; jumped ${s.shifts.toFixed(3)}${s.shifted.length ? ` (${[...new Set(s.shifted)].slice(0, 3).join('; ')})` : ''}` : ''}`);
}

// An hour of twenty values, twenty times a second: the largest that a drive gives.
function largeLog() {
  const log = logEncoder();
  const minutes = 60, values = Array.from({ length: 20 }, (_, i) => ({ key: `v${i}`, label: `Value ${i + 1}`, unit: '', decimals: i % 3 }));
  log.head({ everyMs: 50, profile: 'bench', values });
  for (let ms = 0; ms < minutes * 60000; ms += 50) log.sample(ms, values.map((v, i) => 100 * Math.sin(ms / (900 * (i + 1))) + 20 * Math.sin(ms / 170 + i)));
  return Buffer.concat([logFileStart({ id: 1, kind: 'recorded', from: 0, to: minutes * 60000 }), log.take()]);
}

// Moves the mouse in steps, one for each picture, and gives how long the pictures took.
async function drag(from, to, steps = 40) {
  await page.mouse.move(from.x, from.y);
  await page.mouse.down();
  await page.evaluate(() => {
    window.frames60 = [];
    let last = performance.now();
    const next = () => { const now = performance.now(); window.frames60?.push(now - last); last = now; if (window.frames60) requestAnimationFrame(next); };
    requestAnimationFrame(next);
  });
  for (let i = 1; i <= steps; i += 1) {
    await page.mouse.move(from.x + ((to.x - from.x) * i) / steps, from.y + ((to.y - from.y) * i) / steps);
    await wait(16);
  }
  await page.mouse.up();
  return page.evaluate(() => { const f = window.frames60; window.frames60 = null; return f.sort((a, b) => a - b); });
}
function pictures(what, frames, s) {
  const p95 = frames[Math.floor(frames.length * 0.95)], most = frames[frames.length - 1], bad = most > 200 || p95 > 50;
  failed += bad ? 1 : 0;
  console.log(`${bad ? 'FAIL' : 'PASS'}  ${what.padEnd(34)} a picture every ${Math.round(frames[frames.length >> 1])} ms, 95 % within ${Math.round(p95)}, longest ${Math.round(most)} ms; longest work ${Math.max(0, ...s.long)} ms`);
}

const TABS = ['live', 'display', 'logs', 'can', 'profiles', 'network', 'update'];
const wait = (ms) => page.waitForTimeout(ms);

async function memory() {
  await cdp.send('HeapProfiler.collectGarbage');
  const { metrics } = await cdp.send('Performance.getMetrics');
  const of = (n) => metrics.find((m) => m.name === n)?.value ?? 0;
  return { heapKB: Math.round(of('JSHeapUsedSize') / 1024), nodes: of('Nodes'), listeners: of('JSEventListeners'), work: of('TaskDuration') };
}

try {
  await cdp.send('Performance.enable');
  await cdp.send('Emulation.setCPUThrottlingRate', { rate: cpu });
  await page.goto(url);
  await wait(2500);
  if (args.sniffer) {
    const minutes = Number(args.sniffer), rows = [], places = new Map();
    await page.goto(`${url}#/can`);
    await page.locator('.frame').first().waitFor();
    let last = await memory(), most = 0, wrong = [], ids = 0;
    for (let m = 1; m <= minutes; m += 1) {
      await take();
      await wait(50000);
      const quiet = await take();
      await page.locator('.frame-row').nth(m % 7).tap();
      await page.getByLabel('Filter').tap();
      await page.keyboard.type('7');
      await wait(700);
      await page.keyboard.press('Backspace');
      await wait(1500);
      const s = await take();
      const shown = await page.evaluate(() => [...document.querySelectorAll('.frame')].map((el) => ({
        id: el.querySelector('.fid').textContent, known: !el.querySelector('.fname .muted'), stale: el.classList.contains('stale'),
        bytes: [...el.querySelectorAll('.bytes > span')].map((b) => parseInt(b.textContent, 16)), wide: el.scrollWidth > el.clientWidth + 1,
      })));
      const crowd = shown.filter((f) => !f.known && f.bytes.length === 8);
      const count = (f) => (f.bytes[0] | (f.bytes[1] << 8) | (f.bytes[2] << 16) | (f.bytes[3] << 24)) >>> 0;
      const size = Number(args.crowd || 0);
      for (const f of size ? crowd : []) {
        const n = count(f), place = n % size;
        if (![4, 5, 6, 7].every((b) => f.bytes[b] === ((Math.imul(n, b * 37) >>> 3) & 0xFF))) wrong.push(`${f.id} ${f.bytes.map((b) => b.toString(16).padStart(2, '0')).join('')}`);
        else if ((places.get(f.id) ?? place) !== place) wrong.push(`${f.id} has the message of another ID`);
        places.set(f.id, place);
      }
      if (shown.some((f) => f.wide)) wrong.push('a row is wider than the screen');
      ids = Math.max(ids, shown.length);
      const worst = Math.max(0, ...s.taps.map((t) => t[1])), now = await memory();
      most = Math.max(most, worst);
      rows.push(now);
      console.log(`${String(m).padStart(3)} min: ${shown.length} IDs, ${shown.filter((f) => f.stale).length} of them silent; ${now.heapKB} KB, ${now.nodes} nodes, busy ${((now.work - last.work) / 0.55).toFixed(0)} %; `
        + `slowest answer ${Math.round(worst)} ms; longest work ${Math.max(0, ...quiet.long, ...s.long)} ms${wrong.length ? `; WRONG: ${wrong.slice(0, 3).join(', ')}` : ''}`);
      last = now;
    }
    const early = rows[Math.min(2, rows.length - 1)];
    const ok = !wrong.length && most <= MOST_MS && last.heapKB < early.heapKB * 1.1 + 500 && last.nodes <= early.nodes * 1.05 + 200
      && (!args.crowd || (places.size === Number(args.crowd) && new Set(places.values()).size === places.size));
    console.log(`${ok ? 'PASS' : 'FAIL'}  the sniffer for ${minutes} min with ${ids} IDs: slowest answer ${Math.round(most)} ms, ${early.heapKB} -> ${last.heapKB} KB, ${wrong.length} wrong${args.crowd ? `, ${places.size} IDs of the crowd` : ''}`);
    failed += ok ? 0 : 1;
  } else if (args.open) {
    const minutes = Number(args.open), rows = [];
    let last = await memory();
    const first = last;
    for (let m = 1; m <= minutes; m += 1) {
      await wait(60000);
      const now = await memory();
      rows.push(now);
      console.log(`${String(m).padStart(3)} min: ${now.heapKB} KB, ${now.nodes} nodes, ${now.listeners} listeners, busy ${((now.work - last.work) / 0.6).toFixed(1)} %`);
      last = now;
    }
    const early = rows[Math.min(2, rows.length - 1)];
    const ok = last.heapKB < early.heapKB * 1.1 + 200 && last.nodes <= early.nodes + 50 && last.listeners <= early.listeners + 20;
    console.log(`${ok ? 'PASS' : 'FAIL'}  open for ${minutes} min: ${first.heapKB} -> ${last.heapKB} KB, ${first.nodes} -> ${last.nodes} nodes`);
    failed += ok ? 0 : 1;
  } else {
    report('the first tab loads', await take(), { shifts: true });
    for (const tab of [...TABS, ...TABS]) {
      await page.locator(`nav a[href="#/${tab}"], #tabs a[href="#/${tab}"]`).first().tap();
      await wait(900);
      report(`to ${tab}`, await take(), { shifts: true });
    }
    // Scrolling, with everything open.
    for (const tab of TABS) {
      await page.goto(`${url}#/${tab}`);
      await wait(700);
      await page.evaluate(() => { for (const d of document.querySelectorAll('#view details')) d.open = true; });
      await wait(700);
      await take();
      const frames = await page.evaluate(async () => {
        const times = [];
        let last = performance.now();
        const high = document.documentElement.scrollHeight - innerHeight;
        for (let i = 0; i <= 60; i += 1) {
          scrollTo(0, (high * i) / 60);
          await new Promise(requestAnimationFrame);
          const now = performance.now();
          times.push(now - last);
          last = now;
        }
        return times.sort((a, b) => a - b);
      });
      pictures(`scrolling ${tab}`, frames, await take());
    }
    // The editor of a layout of your own.
    await page.goto(`${url}#/display`);
    await page.locator('#view .layout-card', { hasText: 'Your own' }).evaluate((b) => b.click());
    const editor = page.locator('.editor');
    await editor.scrollIntoViewIfNeeded();
    await wait(500);
    report('opening the editor', await take());
    const item = await editor.locator('.item').first().boundingBox();
    const middle = { x: item.x + item.width / 2, y: item.y + item.height / 2 };
    pictures('dragging in the editor', await drag(middle, { x: middle.x + 60, y: middle.y + 90 }), await take());
    // The graph of a log.
    await page.goto(`${url}#/logs`);
    await wait(600);
    const file = page.waitForEvent('filechooser');
    await page.locator('button', { hasText: 'Open a log file' }).evaluate((b) => b.click());
    const t0 = Date.now();
    const data = largeLog();
    await (await file).setFiles({ name: 'hour.mxlog', mimeType: 'application/octet-stream', buffer: data });
    const chart = page.locator('.log-chart');
    await chart.waitFor();
    await chart.scrollIntoViewIfNeeded();
    console.log(`      a log of an hour, ${Math.round(data.length / 1024)} KB, shows after ${((Date.now() - t0) / 1000).toFixed(1)} s (with making it)`);
    await wait(700);
    await take();
    for (let i = 0; i < 6; i += 1) {
      await chart.press('+');
      await wait(120);
    }
    report('zooming in on an hour', await take());
    const at = await chart.boundingBox();
    pictures('moving the graph', await drag({ x: at.x + at.width * 0.8, y: at.y + 60 }, { x: at.x + at.width * 0.1, y: at.y + 60 }), await take());
    for (let i = 0; i < 6; i += 1) {
      await chart.press('-');
      await wait(120);
    }
    report('zooming out again', await take());
  }
} finally {
  await browser.close();
  child?.kill();
}
process.exitCode = failed ? 1 : 0;
