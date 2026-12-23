// Web interface of the CAN dashboard: tab bar, router, live connection and shared data.

import { answersAreIn, api, onLocked } from './api.js';
import { LiveConnection } from './live.js';
import { phoneClock } from './model/clock.js';
import { LaterFiles } from './model/later.js';
import { buildOf, pageBuildWatcher } from './model/page_build.js';
import { profileProblemText } from './profile/device.js';
import { ask, h, icon, keepRoomForSafeArea, keyboardOnlyByTap, replace, toast } from './ui.js';
import * as livePage from './pages/live.js';
import { lockCard } from './pages/login.js';

// What every file of this page has in its address (model/page_build.js).
const ownBuild = buildOf(import.meta.url);
newIndexFirst();

// The first tab comes with the page; `load` gets the others (model/later.js).
const PAGES = [
  { id: 'live', title: 'Live', icon: 'live', mod: livePage },
  { id: 'display', title: 'Display', icon: 'display', load: () => import('./pages/display.js') },
  { id: 'logs', title: 'Logs', icon: 'logs', load: () => import('./pages/logs.js') },
  { id: 'profiles', title: 'Profiles', icon: 'profiles', load: () => import('./pages/profiles.js') },
  { id: 'can', title: 'CAN', icon: 'can', load: () => import('./pages/can.js') },
  { id: 'network', title: 'Network', icon: 'network', load: () => import('./pages/network.js') },
  { id: 'update', title: 'Update', icon: 'update', load: () => import('./pages/update.js') },
];
const later = new LaterFiles([...document.querySelectorAll('meta[name="later"]')].map((m) => m.getAttribute('content')),
  (path) => import(import.meta.url.replace('/js/app.js', path)));

const wsUrl = `${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/ws`;
const live = new LiveConnection(wsUrl, async () => (await askInfo()).live);

// The value list of the active profile. Fetched again when the profile changes (pg).
const catalog = {
  data: null,
  pg: null,
  waiting: null,
  async get(force = false) {
    if (this.data && !force) return this.data;
    if (!this.waiting) {
      this.waiting = api('GET', '/api/catalog').then((d) => {
        this.data = d;
        this.pg = d.pg;
        return d;
      }).finally(() => { this.waiting = null; });
    }
    return this.waiting;
  },
};

const ctx = { live, catalog, toast, navigate };

let current = null; // { page, cleanup }: a new one each time a tab is opened
const view = document.getElementById('view');
const tabs = document.getElementById('tabs');

let updateReady = ''; // a newer version the dashboard found online

function renderTabs(activeId) {
  replace(tabs, ...PAGES.map((p) => h('a', {
    href: `#/${p.id}`, class: p.id === activeId ? 'on' : '', 'aria-current': p.id === activeId ? 'page' : null,
    title: p.id === 'update' && updateReady ? `Version ${updateReady} is available` : null,
  }, icon(p.icon), p.title, p.id === 'update' && updateReady ? h('span', { class: 'dot', 'aria-label': 'new version' }) : null)));
}

function pageFromHash() {
  const id = (location.hash || '').replace(/^#\/?/, '').split('?')[0];
  return PAGES.find((p) => p.id === id) || PAGES[0];
}

function navigate(id) {
  location.hash = `#/${id}`;
}

async function show() {
  if (lock) return;  // unlock() shows it
  const page = pageFromHash();
  if (current && current.page === page) return;
  const { canLeave } = (current && current.page.mod) || {};
  if (canLeave && !(await canLeave())) {
    location.hash = `#/${current.page.id}`;
    return;
  }
  if (current && current.cleanup) current.cleanup();
  const opened = { page, cleanup: null };
  current = opened;
  renderTabs(page.id);
  document.title = `${page.title} - MX5 Dash`;
  replace(view);
  window.scrollTo(0, 0);
  try {
    if (!page.mod) {
      const waiting = setTimeout(() => { if (current === opened) replace(view, h('p', { class: 'card muted' }, 'Loading…')); }, 400);
      try {
        await later.load(page.id);
        page.mod = await page.load();
      } catch (e) {
        throw await whyNotLoaded(page);
      } finally {
        clearTimeout(waiting);
      }
      if (current !== opened) return;
    }
    view.classList.add('filling');
    answersAreIn(1500).then(() => { if (current === opened) view.classList.remove('filling'); });
    const cleanup = await page.mod.mount(view, ctx);
    if (current === opened) current.cleanup = cleanup;
    else if (cleanup) cleanup();
  } catch (e) {
    if (current !== opened) return;  // locked or left meanwhile
    view.classList.remove('filling');
    replace(view, h('div', { class: 'card' }, h('h2', null, 'This page could not load'),
      h('p', { class: 'muted' }, e.message || String(e)),
      e.reload ? h('button', { class: 'primary', onclick: () => location.reload() }, 'Reload')
        : h('button', { class: 'primary', onclick: () => { current = null; show(); } }, 'Try again')));
  }
}

// The error to show when the files of a tab did not come. After an update the dashboard does not have them any more:
// then only a reload helps (`reload`), and the banner for new software is there too.
async function whyNotLoaded(page) {
  page.misses = (page.misses || 0) + 1;
  try {
    await askInfo();
  } catch (e) {
    return new Error(`The ${page.title} tab was not loaded yet. ${e.message}`);
  }
  if (!newPage.hidden) return Object.assign(new Error(`The dashboard has new software. Reload the page to open the ${page.title} tab.`), { reload: true });
  const error = new Error(`The files of the ${page.title} tab did not come.`);
  // The dashboard answers, and still they do not come: a browser may keep to its first answer.
  return Object.assign(error, { reload: page.misses > 2 });
}

// An index.html of older software (up to 0.9.1), that the browser showed without asking for it: going back, or opening a tab
// again. The dashboard gives it this script, but it may not have all that this script looks for. Asked for once more it is
// the new one; nothing was typed yet.
function newIndexFirst() {
  const script = document.querySelector('script[type="module"]');
  const key = 'dash.reloaded';
  try {
    if (buildOf(script.src) === ownBuild) {
      sessionStorage.removeItem(key);
      return;
    }
    if (sessionStorage.getItem(key) === ownBuild) return;  // that did not help
    sessionStorage.setItem(key, ownBuild);
  } catch (e) {
    return;  // storage blocked: it could go on for ever
  }
  location.reload();
  throw new Error('This page is from before an update of the dashboard: it is loaded again.');
}

// Locked: on another network than the dashboard's own, until this device has logged in (or the
// page is opened there). A new password locks a page that is open.
let lock = '';
const lockHost = document.getElementById('lock');

onLocked((why) => {
  if (lock === why) return;
  lock = why;
  live.pause();
  if (current && current.cleanup) current.cleanup();
  current = null;
  replace(view);
  view.hidden = tabs.hidden = true;
  replace(lockHost, lockCard(why, unlock));
  lockHost.hidden = false;
});

function unlock() {
  lock = '';
  lockHost.hidden = true;
  view.hidden = tabs.hidden = false;
  live.resume();
  show();
}

// Status pills in the top bar.
const connPill = document.getElementById('conn-pill');
const canPill = document.getElementById('can-pill');
const offline = document.getElementById('offline');

// After new firmware the dashboard serves a new page; this one keeps running until reloaded.
// New firmware means a restart, so the page asks each time it connects (again).
// Unsaved changes: the browser asks first (beforeunload below).
const newPage = document.getElementById('newpage');
const pageChanged = pageBuildWatcher(ownBuild);
document.getElementById('newpage-reload').addEventListener('click', () => location.reload());

// Safe mode (after crashes in a row): the dashboard shows the standard screen, with your profile and
// alerts, and after more crashes no values at all. It writes nothing; a save or a restart leaves it.
const safeBanner = document.getElementById('safemode');
document.getElementById('safemode-restart').addEventListener('click', () => {
  api('POST', '/api/restart').then(() => { safeBanner.hidden = true; }).catch(() => {});
});

function showSafeMode(dev) {
  safeBanner.hidden = !(dev && dev.safeMode);
  if (dev && dev.safeMode) {
    document.getElementById('safemode-text').textContent = `Safe mode: the dashboard restarted after ${dev.safeReason || 'crashes in a row'}. `
      + (dev.safeNoValues
        ? 'It went on with your profile and alerts on the standard screen, so it reads neither now: there are no values and NO ALERTS. '
        : 'It shows the standard screen, with your own profile and alerts. ')
      + 'Your settings and profiles are all kept. Change what caused it and save, or restart normally.';
  }
}

// The storage with the settings, profiles and pictures cannot be opened. Nothing in it is erased until
// the user says so; or it was empty, and the dashboard prepared it (a new board).
const noStorage = document.getElementById('nostorage');
const noStorageText = document.getElementById('nostorage-text');
const noStorageButtons = document.getElementById('nostorage-buttons');
const newStorage = document.getElementById('newstorage');
let newStorageSeen = false;
document.getElementById('newstorage-ok').addEventListener('click', () => { newStorageSeen = newStorage.hidden = true; });

function showStorage({ storage = 'ok' } = {}) {
  newStorage.hidden = storage !== 'new' || newStorageSeen;
  noStorage.hidden = storage !== 'error';
  if (storage !== 'error') return;
  noStorageButtons.hidden = false;
  noStorageText.textContent = 'The storage with your settings, profiles and pictures cannot be opened. Nothing in it was erased. '
    + 'The dashboard runs with the standard settings: there are no values and NO ALERTS, and nothing can be saved. '
    + 'Restart it first. If that does not help, erase the storage and start again.';
}

function restarting(text) {
  noStorageButtons.hidden = true;
  noStorageText.textContent = text;
}

document.getElementById('nostorage-restart').addEventListener('click', () => {
  api('POST', '/api/restart').then(() => restarting('The dashboard restarts. When its storage opens again, it has your own Wi-Fi password back. If not, it has a new one: see its screen.'))
    .catch((e) => toast(e.message, 'bad'));
});
document.getElementById('nostorage-erase').addEventListener('click', async () => {
  const sure = await ask({
    title: 'Erase the storage?',
    body: 'ALL settings, profiles and pictures on the dashboard are lost for good. After that it starts as a new one. '
      + 'If you saved a backup, you can put it back on the Update tab.',
    ok: 'Erase everything', danger: true,
  });
  if (!sure) return;
  try {
    await api('POST', '/api/storage/erase', { erase: true }, { timeout: 30000 });
    restarting('The storage has been erased. The dashboard restarts as a new one, with a new Wi-Fi password: see its screen.');
  } catch (e) {
    toast(e.message, 'bad');
  }
});

// The profile that was chosen cannot be used: its built-in copy is, or there are no values at all.
const noProfile = document.getElementById('noprofile');
let profilePg = null;  // of the profile that was asked about
function showProfileProblem(info) {
  const { loaded = true, fromSeed = false, problem = '' } = info.profile || {};
  const { safeNoValues = false, storage = 'ok' } = info.device || {};  // a banner above says it
  noProfile.hidden = safeNoValues || storage === 'error' || (loaded && !fromSeed);
  noProfile.className = `banner ${loaded ? 'banner-warn' : 'banner-bad'}`;
  noProfile.textContent = profileProblemText(fromSeed, problem);
}

// The settings of the screen are there, but cannot be read. In safe mode the banner of that is there already.
const noScreen = document.getElementById('noscreen');
document.getElementById('noscreen-restart').addEventListener('click', () => {
  api('POST', '/api/restart').then(() => { noScreen.hidden = true; }).catch((e) => toast(e.message, 'bad'));
});

// Asked at each connect, by the live connection for its key.
async function askInfo() {
  const info = await api('GET', '/api/info');
  newPage.hidden = !pageChanged(info.firmware && info.firmware.web);
  showSafeMode(info.device);
  showStorage(info.device);
  showProfileProblem(info);
  noScreen.hidden = !info.device?.screenUnread;
  return info;
}

// The dashboard has no clock of its own that survives a power-off (unless its RTC has a
// battery): each time the page connects, it gets the phone's time and time zone.
function sendPhoneTime() {
  api('POST', '/api/time', JSON.stringify(phoneClock())).catch(() => {
    // an older firmware without a clock, or the connection dropped again: not important
  });
}

// The other tabs, once the first one is there: see model/later.js. A file that did not come is asked for again.
let restTimer = null;
async function loadRest() {
  await firstTab;
  if (live.state !== 'open' || !newPage.hidden || await later.loadAll()) return;
  clearTimeout(restTimer);
  restTimer = setTimeout(loadRest, 5000);
}

live.onState((state) => {
  const open = state === 'open';
  if (open) {
    sendPhoneTime();
    clearTimeout(restTimer);
    restTimer = setTimeout(loadRest, 500);
  }
  connPill.textContent = { open: 'Connected', connecting: 'Connecting…', paused: 'Locked' }[state] || 'Reconnecting…';
  connPill.className = `pill ${open ? 'ok' : 'warn'}`;
  offline.hidden = state !== 'reconnecting';
  if (!open) canPill.hidden = true;
});

live.on((msg) => {
  if (msg.t !== 'live') return;
  if (!msg.safe && !safeBanner.hidden) safeBanner.hidden = true;  // a save left safe mode
  const can = msg.can || {};
  let text, cls;
  if (msg.demo) { text = 'Demo values'; cls = 'info'; }
  else if (can.state === 'bus-off' || can.state === 'errors') { text = 'CAN error'; cls = 'bad'; }  // also with good frames in between
  else if (can.data) { text = `CAN ${can.kbps} kbit/s`; cls = 'ok'; }
  else if (can.state === 'failed') { text = 'CAN fault'; cls = 'bad'; }
  else if (can.state === 'detecting') { text = 'CAN: finding speed'; cls = 'warn'; }
  else { text = 'No CAN data'; cls = 'warn'; }
  canPill.textContent = text;
  canPill.className = `pill ${cls}`;
  canPill.hidden = false;
  if ((msg.upd || '') !== updateReady) {
    updateReady = msg.upd || '';
    renderTabs(pageFromHash().id);
  }
  if (catalog.pg !== null && msg.pg !== catalog.pg) {
    catalog.data = null;
    catalog.pg = msg.pg;
  }
  // Another profile: does it work?
  if (profilePg !== null && msg.pg !== profilePg) askInfo().catch(() => {});
  profilePg = msg.pg;
});

window.addEventListener('hashchange', show);
window.addEventListener('beforeunload', (e) => {
  const { isDirty } = (current && current.page.mod) || {};
  if (isDirty && isDirty()) {
    e.preventDefault();
    e.returnValue = '';
  }
});

keyboardOnlyByTap(document);
keepRoomForSafeArea(document, window);
live.start();
const firstTab = show();
