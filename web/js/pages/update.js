// Update: a new version from GitHub when the dashboard has internet, a firmware file (.bin)
// from the phone, or back to the previous firmware. All with two confirmations, progress and the result after the
// restart. Also a backup of the settings (pages/backup_card.js), the report of the last crash
// (pages/crash_card.js) and device information.

import { api, repeat, upload } from '../api.js';
import { checkFirmware, compareVersions } from '../model/firmware.js';
import { parseMarkdown } from '../model/markdown.js';
import { ask, fmtBytes, fmtDuration, h, kvRows, readFile, replace } from '../ui.js';
import { createBackupCard, puttingBack } from './backup_card.js';
import { createCrashCard } from './crash_card.js';
import { NOT_BACK, createFirmwareProgress } from './firmware_progress.js';

// The release notes (Markdown) as elements; never as HTML.
function spansView(spans) {
  return spans.map((s) => {
    if (s.br) return h('br');
    if (s.code) return h('code', null, s.text);
    if (s.strong) return h('strong', null, s.text);
    if (s.em) return h('em', null, s.text);
    if (s.href) return h('a', { href: s.href, target: '_blank', rel: 'noopener noreferrer' }, s.text);
    return s.text;
  });
}

function notesView(text) {
  return h('div', { class: 'md small' }, parseMarkdown(text).map((b) => {
    if (b.type === 'heading') return h(b.level <= 2 ? 'h3' : 'h4', null, spansView(b.spans));
    if (b.type === 'list') return h(b.ordered ? 'ol' : 'ul', null, b.items.map((spans) => h('li', null, spansView(spans))));
    if (b.type === 'code') return h('pre', null, b.text);
    if (b.type === 'rule') return h('hr');
    return h('p', null, spansView(b.spans));
  }));
}

const DOWNLOAD_NOTE = 'The dashboard keeps working while it downloads. On a weak Wi-Fi it continues where the connection dropped; if it cannot finish, nothing changes.';

// device.reset of /api/info: why the dashboard last started.
const RESET_NAMES = {
  powerOn: 'power on',
  restart: 'a restart (button, settings or update)',
  crash: 'a crash',
  watchdog: 'the watchdog (the firmware hung)',
  brownout: 'a supply voltage dip',
  resetPin: 'the reset button or USB',
  other: 'something else',
};

let sendingFirmware = false;  // also while another tab is open

/** A backup is being put back, or firmware goes to the dashboard: a reload would stop it halfway. */
export function isDirty() {
  return puttingBack() || sendingFirmware;
}

export async function canLeave() {
  if (!isDirty()) return true;
  return ask({
    title: 'Leave this tab?', body: 'The dashboard is not ready yet. It goes on while you look at another tab, but do not close or reload the page before it is done.',
    ok: 'Leave', cancel: 'Stay',
  });
}

export async function mount(view, ctx) {
  const { toast } = ctx;
  let state = null;
  let info = null;
  let infoAt = 0;      // when `info` came (Date.now())
  let chosen = null;   // { file, check }
  let phase = 'idle';  // idle | uploading | downloading | restarting | backup
  let card = null;     // the progress of an update (pages/firmware_progress.js)
  let mark = null;     // what the dashboard was when it began: see begin()
  let sent = 0;        // how much of a release the dashboard has downloaded, 0..1
  let gone = false;    // the page was left
  let timer = null;
  let fast = null;     // stops the polling while the dashboard checks or downloads
  let target = null;   // version being installed
  let notesOpen = false;  // "What is new", kept when the card is drawn again
  let drawn = {};      // what each card was drawn from at the last look
  let lost = null;     // the card that says the dashboard did not come back, until it answers

  const resultHost = h('div');
  const onlineHost = h('section', { class: 'card' });
  const installHost = h('section', { class: 'card' });
  const deviceHost = h('details', { class: 'card' });
  const deviceRows = h('dl', { class: 'kv small' });
  const backup = createBackupCard({ ctx, onBusy: (busy) => setPhase(busy ? 'backup' : 'idle') });
  const crash = createCrashCard({ ctx });
  replace(view, resultHost, crash.el, onlineHost, installHost, backup.el, deviceHost);

  // No update or restart while a backup is made or put back, and no backup during an update.
  function setPhase(p) {
    phase = p;
    drawn = {};
    onlineHost.inert = installHost.inert = deviceHost.inert = p === 'backup';
    backup.el.inert = p !== 'idle' && p !== 'backup';
  }

  if (backup.busy()) setPhase('backup');  // it began before another tab was opened

  async function refresh() {
    try {
      [state, info] = await Promise.all([api('GET', '/api/update'), api('GET', '/api/info')]);
      infoAt = Date.now();
    } catch (e) {
      // A card that says what to do about it keeps saying that.
      drawn = {};
      if (phase === 'idle' && lost !== installHost) replace(installHost, h('h2', null, 'Firmware'), h('p', { class: 'muted' }, e.message));
      return;
    }
    if (lost) drawn = {};
    lost = null;
    // What is made again under a finger misses the tap, so only a card that looks different now.
    const { online, ...rest } = state;
    const differs = (name, of) => {
      const now = JSON.stringify(of);
      const same = drawn[name] === now;
      drawn[name] = now;
      return !same;
    };
    if (phase === 'idle') backup.el.inert = !!state.uploading;  // the dashboard restarts after that
    if (differs('result', [rest, phase])) renderResult();
    const o = state.online || {};
    if (phase === 'idle' && (o.state === 'downloading' || o.state === 'installed') && o.latest) {
      followDownload(o.latest.version);  // opened or reloaded while it downloads
    } else if (phase === 'idle' || phase === 'backup') {
      if (differs('install', [rest, releaseRepo()])) renderInstall();
      if (differs('online', { ...online, version: state.version, checkedAgoS: Number.isFinite(online?.checkedAgoS) && ago(online.checkedAgoS) })) renderOnline();
    }
    renderDevice();
    await crash.update(info.device);
  }

  function stopFast() {
    if (fast) fast();
    fast = null;
  }

  // ---- updates from GitHub ------------------------------------------------------------

  function ago(s) {
    if (s < 60) return 'just now';
    if (s < 3600) return `${Math.round(s / 60)} min ago`;
    return `${Math.round(s / 3600)} h ago`;
  }

  async function check() {
    try {
      await api('POST', '/api/update/check');
      state.online.state = 'checking';
      renderOnline();
      stopFast();
      fast = repeat(async () => {
        try {
          state = await api('GET', '/api/update');
        } catch (e) {
          return;
        }
        if (state.online.state !== 'checking') {
          stopFast();
          renderOnline();
        }
      }, 1000);
    } catch (e) {
      toast(e.message, 'bad', 6000);
    }
  }

  function renderOnline() {
    const o = state.online || { internet: false, state: 'idle' };
    const parts = [h('h2', null, 'Updates from the internet')];
    const checkBtn = (label) => h('button', { onclick: check, disabled: !o.internet }, label);
    const when = o.checkedAgoS !== undefined ? ` Checked ${ago(o.checkedAgoS)}.` : '';
    const L = o.latest;
    if (o.state === 'checking') {
      parts.push(h('p', { class: 'muted' }, 'Looking for a new version on GitHub…'));
    } else if (o.state === 'available' && L && L.newer) {
      parts.push(h('div', { class: 'banner banner-ok', style: { margin: 0 } },
        h('strong', null, `Version ${L.version} is available`), L.name ? ` · ${L.name}` : '',
        h('div', { class: 'small' }, `You have ${state.version}. Download ${fmtBytes(L.size)}.`)));
      if (L.notes) {
        const notes = h('details', { class: 'notes', open: notesOpen, ontoggle: () => { notesOpen = notes.open; } },
          h('summary', null, 'What is new'), notesView(L.notes));
        parts.push(notes);
      }
      if (L.problem) {  // the dashboard refuses it: say so before the download
        parts.push(h('div', { class: 'banner banner-warn', style: { margin: 0 } },
          `${L.problem} Check again later, or install a firmware file yourself, below.`),
        h('div', { class: 'row' }, checkBtn('Check again')));
      } else {
        parts.push(h('div', { class: 'row end' }, h('button', { class: 'primary', onclick: () => installOnline(L) }, `Install ${L.version}`)));
      }
      if (!o.internet) parts.push(h('p', { class: 'small', style: { color: 'var(--warn)' } }, 'The dashboard lost its internet connection. Connect it again on the Network tab to install.'));
    } else if (!o.internet) {
      parts.push(h('p', { class: 'small muted' }, 'The dashboard has no internet now. To get updates from GitHub, connect it to a home network or a phone hotspot on the Network tab. It then looks for a new version by itself.'),
        h('div', { class: 'row' }, h('a', { class: 'btn', href: '#/network' }, 'Open Network')));
    } else if (o.state === 'upToDate') {
      parts.push(h('p', { class: 'muted' }, `You have the latest version${L ? ` (${L.version})` : ''}.${when}`), h('div', { class: 'row' }, checkBtn('Check again')));
    } else if (o.state === 'noRelease') {
      parts.push(h('p', { class: 'muted' }, `${o.message || 'No release has been published yet.'}${when}`), h('div', { class: 'row' }, checkBtn('Check again')));
    } else if (o.state === 'failed') {
      parts.push(h('div', { class: 'banner banner-warn', style: { margin: 0 } }, o.message || 'That did not work.'), h('div', { class: 'row' }, checkBtn('Try again')));
    } else {
      parts.push(h('p', { class: 'small muted' }, 'The dashboard looks for a new version by itself once it has internet.'), h('div', { class: 'row' }, checkBtn('Check now')));
    }
    replace(onlineHost, h('div', { class: 'stack' }, parts));
  }

  async function installOnline(release) {
    if (!(await confirmInstall(release.version, 'It downloads the new version from GitHub, installs it and restarts.'))) return;
    try {
      await api('POST', '/api/update/install', { version: release.version });
    } catch (e) {
      toast(`Not installed: ${e.message}`, 'bad', 8000);
      refresh();
      return;
    }
    followDownload(release.version);
  }

  // Shows the progress of the download on the dashboard until it restarts. Every 2 s: on a
  // weak Wi-Fi the download needs the airtime more than this page needs news.
  function followDownload(version) {
    setPhase('downloading');
    target = version;
    sent = 0;
    begin(onlineHost, 'online', `Installing ${version}`, DOWNLOAD_NOTE);
    card.show(0, 'Starting the download…');
    installHost.hidden = true;  // one update at a time
    stopFast();
    fast = repeat(pollDownload, 2000, { now: true });
  }

  async function pollDownload() {
    let s;
    try {
      s = await api('GET', '/api/update');
    } catch (e) {
      // No answer: it restarted (or the Wi-Fi hiccuped). Wait for it either way.
      if (sent >= 1) afterInstall();
      return;
    }
    const o = s.online || {};
    if (o.state === 'downloading') {
      sent = o.total ? o.received / o.total : 0;
      const done = `${Math.round(sent * 100)}% (${fmtBytes(o.received)} of ${fmtBytes(o.total)})`;
      if (o.retrying) {
        card.show(sent, `The connection to GitHub dropped at ${done}. Trying again; the download continues where it stopped.`);
      } else {
        card.show(sent, sent < 1 ? `Downloading… ${done}` : 'Checking and installing…');
      }
    } else if (o.state === 'installed' || s.version === target) {  // it may have restarted already
      sent = 1;
      afterInstall();
    } else {
      stopFast();
      setPhase('idle');
      card = null;
      target = null;
      installHost.hidden = false;
      toast(`Not installed: ${o.message || 'the download stopped.'}`, 'bad', 10000);
      state = s;
      renderOnline();
      renderInstall();
    }
  }

  async function afterInstall() {
    stopFast();
    card.show(1, 'Checking and installing…');
    await restarts(onlineHost, 'Updates from the internet', target, 0);
  }

  // ---- the same for every way ---------------------------------------------------------------

  // The progress card in `host`, from now on until the dashboard runs the new firmware. It is
  // started from the slot that is next, and the uptime of the last look tells a restart. What came
  // of an update before goes: the card says what comes of this one.
  function begin(host, way, title, note) {
    if (card) card.stop();
    card = createFirmwareProgress({ way, title, note });
    mark = { slot: state.next, before: { uptimeS: info.device.uptimeS, at: infoAt } };
    drawn = {};
    replace(host, card.el);
    replace(resultHost);
  }

  // The dashboard restarts into `version`, looked at from `firstMs` on: the card follows it until
  // it runs, and says what came of it. If it stays away, `host` says so under `title` until it
  // answers after all.
  async function restarts(host, title, version, firstMs, unsure = false) {
    setPhase('restarting');
    const end = await card.follow({ ...mark, firstMs, unsure });
    if (end.result === 'stopped' || gone) return;
    if (end.result === 'lost') {
      lost = host;
      replace(host, h('h2', null, title), h('div', { class: 'banner banner-warn', style: { margin: 0 } }, NOT_BACK));
    } else if (end.result === 'same') {
      card.end('bad', `Not installed: the dashboard still runs ${end.update.version}. The connection broke off when all of the file was sent; try again.`);
    } else if (end.result === 'done') {
      card.end('ok', `Done: the dashboard runs ${end.update.version}.`);
    } else {
      const last = end.update.last;
      card.end('bad', `${version} did not start properly, so the dashboard went back to ${end.update.version}.`,
        last && last.result === 'rolledBack' && last.message ? last.message : '');
    }
    if (end.result !== 'lost') {
      await new Promise((r) => { setTimeout(r, 4000); });  // time to read it
      if (gone) return;
    }
    card = null;
    setPhase('idle');
    target = null;
    installHost.hidden = false;
    if (end.result !== 'lost') await refresh();
  }

  function renderResult() {
    const parts = [];
    const last = state.last;
    if (last && last.result === 'installed') {
      const cmp = compareVersions(last.version, last.from);
      const what = cmp > 0 ? `Updated from ${last.from} to ${last.version}.`
        : (cmp < 0 ? `Went back from ${last.from} to ${last.version}.` : `Installed ${last.version} again.`);
      parts.push(h('div', { class: 'banner banner-ok', style: { margin: '0 0 14px' } },
        `${what} It runs normally.`,
        h('div', { class: 'row' }, h('button', { class: 'small', onclick: dismiss }, 'OK'))));
    } else if (last && last.result === 'rolledBack') {
      parts.push(h('div', { class: 'banner banner-bad', style: { margin: '0 0 14px' } },
        `The update to ${last.version} did not start properly, so the dashboard went back to ${last.from || 'the previous firmware'}. Nothing else changed.`,
        last.message ? h('div', { class: 'small' }, last.message) : null,
        h('div', { class: 'row' }, h('button', { class: 'small', onclick: dismiss }, 'OK'))));
    }
    if (state.pendingVerify) {
      parts.push(h('div', { class: 'banner banner-info', style: { margin: '0 0 14px' } },
        'This firmware is new and is being tried out. It is kept once it has run normally for a few seconds; otherwise the dashboard goes back to the previous one by itself.'));
    }
    replace(resultHost, ...parts);
  }

  async function dismiss() {
    try {
      await api('DELETE', '/api/update/last');
    } catch (e) {
      // shown again next time; harmless
    }
    state.last = null;
    renderResult();
  }

  async function choose(file) {
    if (!file) return;
    let check;
    if (state.maxBytes && file.size > state.maxBytes) {
      check = { ok: false, error: `The file is ${fmtBytes(file.size)}; the dashboard has room for ${fmtBytes(state.maxBytes)}.` };
    } else {
      try {
        const bytes = new Uint8Array(await readFile(file));
        check = checkFirmware(bytes, { chipId: state.chipId, app: state.app, hw: state.hw });
      } catch (e) {
        check = { ok: false, error: e.message };
      }
    }
    chosen = { file, check };
    renderInstall();
  }

  // The two confirmations before any install: the version, then the power warning.
  async function confirmInstall(v, how, title = `Install firmware ${v}?`) {
    const cmp = compareVersions(v, state.version);
    const first = await ask({
      title,
      body: h('div', null,
        h('p', { class: 'muted' }, `The dashboard now runs ${state.version}. ${cmp < 0 ? 'This version is OLDER. ' : (cmp === 0 ? 'This is the same version. ' : '')}${how}`),
        h('p', { class: 'muted' }, 'The current firmware is kept: if the new one does not start properly, the dashboard goes back to it by itself. Your settings stay.')),
      ok: 'Continue',
    });
    if (!first) return false;
    return ask({
      title: 'Keep the power on',
      body: h('div', null,
        h('p', null, h('strong', null, "Keep the ignition on and don't disconnect power"), ' until the dashboard has restarted, about a minute.'),
        h('p', { class: 'muted' }, 'Keep this page open and your phone near the car. If the power does go off, the dashboard starts the old firmware.')),
      ok: 'Start the update',
    });
  }

  async function install() {
    const v = chosen.check.id.version;
    if (!(await confirmInstall(v, 'It installs the file and restarts.'))) return;

    setPhase('uploading');
    begin(installHost, 'file', `Installing ${v}`);
    const sending = (p) => card.show(p, p < 1 ? `Sending… ${Math.round(p * 100)}%` : 'Checking and installing…');
    sending(0);
    let res;
    let unsure = false;
    sendingFirmware = true;
    try {
      res = await upload('/api/update', chosen.file, sending).catch((e) => {
        unsure = !!e.unanswered;  // all of it is there, so it may be restarting into it now
        if (!unsure) throw e;
      });
    } catch (e) {
      card = null;
      setPhase('idle');
      toast(`Not installed: ${e.message}`, 'bad', 8000);
      renderInstall();
      return;
    } finally {
      sendingFirmware = false;
    }
    chosen = null;
    const { version, restartInMs } = res || {};
    await restarts(installHost, 'Firmware', version || v, restartInMs || 2000, unsure);
  }

  // The other firmware is still on the dashboard: the one from before the last update, or the
  // newer one after going back.
  async function goBack() {
    const { version } = state.previous;
    const newer = compareVersions(version, state.version) > 0;
    const how = newer
      ? 'It restarts into this newer firmware, which is still on the dashboard.'
      : 'It restarts into the firmware from before the last update, which is still on the dashboard. What is newer than that version is gone until you update again, also what protects this page, and it may not know all your settings.';
    if (!(await confirmInstall(version, how, `${newer ? 'Switch' : 'Go back'} to firmware ${version}?`))) return;
    let res;
    try {
      res = await api('POST', '/api/update/previous', { version });
    } catch (e) {
      toast(`Not changed: ${e.message}`, 'bad', 8000);
      refresh();
      return;
    }
    begin(installHost, 'back', `${newer ? 'Switching' : 'Going back'} to ${version}`);
    await restarts(installHost, 'Firmware', version, (res && res.restartInMs) || 2000);
  }

  // The GitHub repository the firmware takes its releases from ("owner/name"), or null.
  function releaseRepo() {
    const repo = state && state.online && state.online.repo;
    return typeof repo === 'string' && /^[\w.-]+\/[\w.-]+$/.test(repo) ? repo : null;
  }

  function renderInstall() {
    const input = h('input', { type: 'file', accept: '.bin,application/octet-stream', class: 'hidden', onchange: () => choose(input.files[0]) });
    const repo = releaseRepo();
    // On another network than the dashboard's own, a file is refused (dash::checkRequest): anybody
    // there could listen in and send one too.
    const elsewhere = !!state && state.ownWifi === false;
    const parts = [
      h('h2', null, 'Install a file'),
      elsewhere
        ? h('p', { class: 'small muted' }, 'A file can only be installed on the dashboard\'s own Wi-Fi: on this network anybody could send one. Connect this phone to the dashboard\'s Wi-Fi and open http://192.168.4.1/. Installing from the internet, above, works from here.')
        : h('p', { class: 'small muted' }, 'No internet in the car? Download firmware.bin of a newer version on your phone, then choose it here. The file is checked before it is sent.'),
      repo && h('p', { class: 'small muted' }, `Every version is on GitHub, with its firmware.bin under Assets: github.com/${repo}/releases. While the phone is on the dashboard's Wi-Fi it needs mobile data for that.`),
      input,
      h('div', { class: 'row' },
        elsewhere ? null : h('button', { onclick: () => input.click(), disabled: state && state.uploading }, chosen ? 'Choose another file' : 'Choose file'),
        repo && h('a', { class: 'btn', href: `https://github.com/${repo}/releases/latest`, target: '_blank', rel: 'noopener noreferrer' }, 'Releases on GitHub')),
    ];
    if (state && state.uploading) parts.push(h('p', { class: 'small muted' }, 'Another update is running right now.'));
    if (chosen && !elsewhere) {
      const c = chosen.check;
      parts.push(h('div', { class: 'item', style: { marginTop: '12px', borderRadius: '12px' } },
        h('div', { class: 'title' }, chosen.file.name),
        h('div', { class: 'sub' }, fmtBytes(chosen.file.size))));
      if (!c.ok) {
        parts.push(h('div', { class: 'banner banner-bad', style: { margin: '12px 0 0' } }, c.error));
      } else {
        const cmp = compareVersions(c.id.version, state.version);
        const note = cmp > 0 ? 'newer than' : (cmp === 0 ? 'the same as' : 'older than');
        parts.push(h('div', { class: `banner ${cmp > 0 ? 'banner-ok' : 'banner-warn'}`, style: { margin: '12px 0 0' } },
          `Dashboard firmware ${c.id.version}, ${note} the running ${state.version}.`));
        parts.push(h('div', { class: 'row end', style: { marginTop: '12px' } },
          h('button', { class: 'primary', onclick: install }, 'Install')));
      }
    }
    if (state && state.previous) {
      const v = state.previous.version;
      const newer = compareVersions(v, state.version) > 0;
      parts.push(h('div', { class: 'row between', style: { marginTop: '12px' } },
        h('span', { class: 'small muted' }, `The ${newer ? 'newer' : 'previous'} firmware, ${v}, is still on the dashboard.`),
        h('button', { class: 'small', onclick: goBack }, `${newer ? 'Switch' : 'Go back'} to ${v}`)));
    }
    replace(installHost, h('div', { class: 'stack' }, parts));
  }

  function renderDevice() {
    const fw = info.firmware;
    const dev = info.device;
    const rows = [
      ['Firmware', fw.version],
      ['Built', fw.built],
      ['Platform', `ESP-IDF ${fw.idf}, Arduino ${fw.arduino}`],
      ['Chip', dev.chip],
      ['Running for', fmtDuration(dev.uptimeS)],
      ['Started by', RESET_NAMES[dev.reset] || dev.reset || 'unknown'],
      ['Free memory', `${fmtBytes(dev.heapFree)} (lowest ${fmtBytes(dev.heapMin)}), PSRAM ${fmtBytes(dev.psramFree)}`],
      ...(Number.isFinite(dev.ownTempC) ? [['Temperature of the display itself', `${dev.ownTempC} °C`]] : []),
      ['Storage', `${fmtBytes(dev.fsUsed)} of ${fmtBytes(dev.fsTotal)} used`],
      ['App slots', `running ${state.running}, next update to ${state.next}`],
    ];
    if (!deviceRows.isConnected) {
      replace(deviceHost,
        h('summary', null, 'Device'), deviceRows,
        h('div', { class: 'row end', style: { marginTop: '12px' } },
          h('button', { class: 'danger', onclick: restart }, 'Restart dashboard')));
    }
    replace(deviceRows, kvRows(rows));
  }

  async function restart() {
    if (!(await ask({ title: 'Restart the dashboard?', body: 'The screen is dark for a few seconds. This page reconnects by itself.', ok: 'Restart', danger: true }))) return;
    try {
      await api('POST', '/api/restart');
      toast('Restarting…', 'info');
    } catch (e) {
      toast(e.message, 'bad');
    }
  }

  await refresh();
  timer = repeat(() => (phase === 'idle' && document.visibilityState === 'visible' ? refresh() : null), 5000);
  return () => {
    gone = true;
    timer();
    stopFast();
    backup.destroy();
    if (card) card.stop();
  };
}
