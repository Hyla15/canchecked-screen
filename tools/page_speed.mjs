// How long the web page takes to open, in a real Chromium:
//
//   node tools/page_speed.mjs [address] [--runs=3] [--cpu=4] [--request=12] [--kbps=600] [--rtt=10] [--all]
//
// Without an address: this repository's page on a mock server of its own, at the speed of the dashboard (the last three
// options, see tools/slow_link.mjs). With one: that server as it is, for example a dashboard on the network, or a mock
// server of an older commit; with --slow at the speed of the dashboard too.
// --cpu: how many times slower than this computer the page's own work goes, as on a phone. --all: every single request.
//
// Every run is a browser that was never here. It opens the page ("first"), once more in a new tab ("again") and reloads
// it ("reload"); a second one opens Display as soon as it can, and the other tabs once nothing is loaded any more.
// "usable": the first tab is there, with its controls and the names of the values; "values": the first one shows.
// "all there": the files of the other tabs have come too.
// Which browser: see tools/chromium.mjs. No dependencies.

import { Browser, startMock } from './chromium.mjs';
import { isMain } from './cli.mjs';
import { DASHBOARD, slowLink } from './slow_link.mjs';

const TABS = ['live', 'display', 'logs', 'profiles', 'can', 'network', 'update'];

// Runs in the page before anything of its own: when what was there first.
function watchPage() {
  const times = {};
  Object.defineProperty(window, 'dashTimes', { value: times });
  const seen = (what) => { times[what] ??= performance.now(); };
  const look = () => {
    const view = document.getElementById('view');
    const lock = document.getElementById('lock');
    if (lock && !lock.hidden && lock.firstChild) seen('usable');
    if (!view || view.classList.contains('filling')) return;
    const live = /^(#\/(live)?)?$/.test(location.hash);
    if (view.querySelector(live ? '.value .num' : 'h2')) seen('usable');
    const num = view.querySelector('.value .num');
    if (num && num.textContent !== '--') seen('values');
  };
  new MutationObserver(look).observe(document, { subtree: true, childList: true, characterData: true, attributes: true });
}

// What came of a visit that `go` starts: { usable, values, requests, bytes, all, allRequests, allBytes, list }, times in ms from its start.
async function visit(tab, go) {
  await tab.run('window.dashOld = true');
  tab.forget();
  await go();
  const times = await tab.until('!window.dashOld && window.dashTimes?.usable && window.dashTimes.values && window.dashTimes', 'the first tab', 30000)
    .catch(() => tab.until('window.dashTimes?.usable && window.dashTimes', 'the first tab', 1000));
  await tab.quiet();
  const all = [...tab.requests.values()].sort((a, b) => a.at - b.at);
  const start = all[0].at;
  for (const r of all) Object.assign(r, { from: (r.at - start) * 1000, to: (r.end - start) * 1000 });
  const early = all.filter((r) => r.from < times.usable);
  return {
    ...times, requests: early.length, bytes: sum(early), allRequests: all.length, allBytes: sum(all),
    all: Math.max(...all.map((r) => r.to)), list: all,
  };
}

// Ms until tab `id` is there after a tap.
async function open(tab, id) {
  return tab.run(`new Promise((resolve) => {
    const t = performance.now();
    const view = document.getElementById('view');
    const there = () => (document.title.toLowerCase().startsWith('${id} ') && view.querySelector('h2') ? resolve(performance.now() - t) : false);
    new MutationObserver(there).observe(view, { subtree: true, childList: true });
    location.hash = '#/${id}';
  })`);
}

const sum = (requests) => requests.reduce((n, r) => n + r.bytes, 0);
const median = (list) => [...list].sort((a, b) => a - b)[list.length >> 1];

async function measure(url, { runs, cpu }) {
  const visits = { first: [], again: [], reload: [] };
  const opened = Object.fromEntries(TABS.slice(1).map((id) => [id, []]));
  for (let run = 0; run < runs; run++) {
    const browser = new Browser();
    try {
      let tab = await browser.tab({ cpu, watch: watchPage });
      visits.first.push(await visit(tab, () => tab.send('Page.navigate', { url })));
      await tab.close();
      tab = await browser.tab({ cpu, watch: watchPage });
      visits.again.push(await visit(tab, () => tab.send('Page.navigate', { url })));
      visits.reload.push(await visit(tab, () => tab.send('Page.reload')));
    } finally {
      await browser.close();
    }
    const other = new Browser();
    try {
      const tab = await other.tab({ cpu, watch: watchPage });
      await tab.send('Page.navigate', { url });
      await tab.until('window.dashTimes?.usable', 'the first tab');
      opened.display.push(await open(tab, 'display'));
      await tab.quiet();
      for (const id of TABS.slice(2)) opened[id].push(await open(tab, id));
    } finally {
      await other.close();
    }
  }
  return { visits, opened };
}

async function main(args) {
  const option = (name, dflt) => args.find((a) => a.startsWith(`--${name}=`))?.slice(name.length + 3) ?? dflt;
  const address = args.find((a) => a.startsWith('http://'));
  const link = Object.fromEntries(Object.entries(DASHBOARD).map(([k, v]) => [k, Number(option(k, v))]));
  const mock = address ? null : await startMock();
  const slow = mock || args.includes('--slow') ? await slowLink(address || mock.url, link) : null;
  const how = { runs: Number(option('runs', 3)), cpu: Number(option('cpu', 4)) };
  try {
    const { visits, opened } = await measure(slow ? slow.url : address, how);
    console.log(`${address || 'The page of this repository'}, ${slow ? `${link.request} ms per request, ${link.kbps} KB/s, a round trip of ${link.rtt} ms` : 'as it is'}, `
      + `a processor ${how.cpu} times as slow; the median of ${how.runs}.\n`);
    const row = (cells) => console.log(cells.map((c, i) => String(c)[i ? 'padStart' : 'padEnd'](i ? 12 : 8)).join(''));
    row(['visit', 'usable', 'values', 'requests', 'KB', 'all there', 'requests', 'KB']);
    for (const [name, list] of Object.entries(visits)) {
      const of = (key) => median(list.map((v) => v[key] ?? NaN));
      const ms = (key) => `${Math.round(of(key))} ms`;
      const kb = (key) => (of(key) / 1024).toFixed(1);
      row([name, ms('usable'), ms('values'), of('requests'), kb('bytes'), ms('all'), of('allRequests'), kb('allBytes')]);
    }
    console.log('\nOpening a tab: Display as soon as the first one is usable, the others when nothing is loaded any more.');
    console.log(Object.entries(opened).map(([id, list]) => `${id} ${Math.round(median(list))} ms`).join(', '));
    if (args.includes('--all')) {
      for (const [name, list] of Object.entries(visits)) {
        console.log(`\n${name}:`);
        for (const r of list[0].list) console.log(`${String(Math.round(r.from)).padStart(6)} - ${String(Math.round(r.to)).padStart(5)} ms  ${r.status ?? r.failed ?? ''}  ${String(r.bytes).padStart(6)}  ${new URL(r.url).pathname}`);
      }
    }
  } finally {
    if (slow) slow.stop();
    if (mock) mock.stop();
  }
}

if (isMain(import.meta.url)) await main(process.argv.slice(2));
