// Update: a new version from GitHub when the dashboard has internet, a firmware file (.bin)
// from the phone, or back to the previous firmware. All with two confirmations, progress and the result after the
// restart. Also a backup of the settings (pages/backup_card.js) and device information.

import { api, repeat, upload, waitForDashboard } from '../api.js';
import { checkFirmware, compareVersions } from '../model/firmware.js';
import { parseMarkdown } from '../model/markdown.js';
import { ask, fmtBytes, fmtDuration, h, kvRows, replace } from '../ui.js';
import { createBackupCard } from './backup_card.js';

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

// What is said during every installation, from the internet or from a file.
const POWER_NOTE = "Keep the ignition on and don't disconnect power. Keep this page open.";

// What a card shows while the dashboard restarts with the new firmware; `what` is installed.
function restartingView(what) {
  return [h('h2', null, 'Restarting'),
    h('p', { class: 'muted' }, `${what} is installed. The dashboard restarts and tries it out. This page reconnects by itself.`),
    h('p', { class: 'small muted' }, 'If your phone moved to another Wi-Fi, connect it to the dashboard Wi-Fi again.')];
}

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

export async function mount(view, ctx) {
  const { toast } = ctx;
  let state = null;
  let info = null;
  let chosen = null;   // { file, check }
  let phase = 'idle';  // idle | uploading | downloading | restarting | backup
  let progress = 0;
  let timer = null;
  let fast = null;     // stops the polling while the dashboard checks or downloads
  let target = null;   // version being installed
  let notesOpen = false;  // "What is new", kept when the card is drawn again
  let lost = null;     // the card that says the dashboard did not come back, until it answers

  const resultHost = h('div');
  const onlineHost = h('section', { class: 'card' });
  const installHost = h('section', { class: 'card' });
  const deviceHost = h('details', { class: 'card' });
  const backup = createBackupCard({ ctx, onBusy: (busy) => setPhase(busy ? 'backup' : 'idle') });
  replace(view, resultHost, onlineHost, installHost, backup.el, deviceHost);

  // No update or restart while a backup is made or put back, and no backup during an update.
  function setPhase(p) {
    phase = p;
    onlineHost.inert = installHost.inert = deviceHost.inert = p === 'backup';
    backup.el.inert = p !== 'idle' && p !== 'backup';
  }

  // The dashboard refuses new firmware while anybody can know its Wi-Fi password.
  const defaultPassword = () => !!(info && info.wifi && info.wifi.ap && info.wifi.ap.defaultPassword);
  const passwordFirst = () => h('div', { class: 'banner banner-warn', style: { margin: '12px 0 0' } },
    'Choose your own password for the dashboard Wi-Fi first. With the default one, anybody near the car could install firmware.',
    h('div', { class: 'row' }, h('a', { class: 'btn', href: '#/network' }, 'Open Network')));

  async function refresh() {
    try {
      [state, info] = await Promise.all([api('GET', '/api/update'), api('GET', '/api/info')]);
    } catch (e) {
      // A card that says what to do about it keeps saying that.
      if (phase === 'idle' && lost !== installHost) replace(installHost, h('h2', null, 'Firmware'), h('p', { class: 'muted' }, e.message));
      return;
    }
    lost = null;
    renderResult();
    const o = state.online || {};
    if (phase === 'idle' && (o.state === 'downloading' || o.state === 'installed') && o.latest) {
      followDownload(o.latest.version);  // opened or reloaded while it downloads
    } else if (phase === 'idle') {
      renderInstall();
      renderOnline();
    }
    renderDevice();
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
      if (defaultPassword()) parts.push(passwordFirst());
      else parts.push(h('div', { class: 'row end' }, h('button', { class: 'primary', onclick: () => installOnline(L) }, `Install ${L.version}`)));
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
    progress = 0;
    renderOnlineProgress('Starting the download…');
    stopFast();
    fast = repeat(pollDownload, 2000, { now: true });
  }

  async function pollDownload() {
    let s;
    try {
      s = await api('GET', '/api/update');
    } catch (e) {
      // No answer: it restarted (or the Wi-Fi hiccuped). Wait for it either way.
      if (progress >= 1) afterInstall();
      return;
    }
    const o = s.online || {};
    if (o.state === 'downloading') {
      progress = o.total ? o.received / o.total : 0;
      const done = `${Math.round(progress * 100)}% (${fmtBytes(o.received)} of ${fmtBytes(o.total)})`;
      if (o.retrying) {
        renderOnlineProgress(`The connection to GitHub dropped at ${done}. Trying again; the download continues where it stopped.`);
      } else {
        renderOnlineProgress(progress < 1 ? `Downloading… ${done}` : 'Checking and installing…');
      }
    } else if (o.state === 'installed' || s.version === target) {  // it may have restarted already
      progress = 1;
      afterInstall();
    } else {
      stopFast();
      setPhase('idle');
      target = null;
      installHost.hidden = false;
      toast(`Not installed: ${o.message || 'the download stopped.'}`, 'bad', 10000);
      state = s;
      renderOnline();
      renderInstall();
    }
  }

  function renderOnlineProgress(text) {
    const bar = h('div', { style: { width: `${Math.round(progress * 100)}%` } });
    replace(onlineHost, h('h2', null, `Installing ${target}`),
      h('div', { class: 'progress', role: 'progressbar' }, bar), h('p', { class: 'muted' }, text),
      h('p', { class: 'small' }, POWER_NOTE),
      h('p', { class: 'small muted' }, 'The dashboard keeps working while it downloads. On a weak Wi-Fi it continues where the connection dropped; if it cannot finish, nothing changes.'));
    installHost.hidden = true;  // one update at a time
  }

  async function afterInstall() {
    stopFast();
    setPhase('restarting');
    replace(onlineHost, restartingView(`Version ${target}`));
    await reconnect(target, 3000, onlineHost, 'Updates from the internet');
  }

  // After an installation: waits until the dashboard is back (asking from `firstMs` on: it has
  // to restart first) and says so when `version` runs. If it stays away, `host` says that,
  // under `title`, until it answers after all.
  async function reconnect(version, firstMs, host, title) {
    let after;
    try {
      await new Promise((r) => setTimeout(r, firstMs));
      after = await waitForDashboard({ path: '/api/update' });
    } catch (e) {
      lost = host;
      replace(host, h('h2', null, title), h('div', { class: 'banner banner-warn', style: { margin: 0 } }, e.message));
      return;
    } finally {
      setPhase('idle');
      target = null;
      installHost.hidden = false;
    }
    if (after.version === version) toast(`The dashboard runs ${after.version} now.`, 'ok', 6000);
    await refresh();
  }

  function renderResult() {
    const parts = [];
    const last = state.last;
    if (last && last.result === 'installed') {
      parts.push(h('div', { class: 'banner banner-ok', style: { margin: '0 0 14px' } },
        `Updated from ${last.from} to ${last.version}. It runs normally.`,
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
      const bytes = new Uint8Array(await file.arrayBuffer());
      check = checkFirmware(bytes, { chipId: state.chipId, app: state.app, hw: state.hw });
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
    progress = 0;
    renderInstall();
    let res;
    try {
      res = await upload('/api/update', chosen.file, (p) => { progress = p; renderProgress(); });
    } catch (e) {
      setPhase('idle');
      toast(`Not installed: ${e.message}`, 'bad', 8000);
      renderInstall();
      return;
    }
    await restarts(res);
  }

  // The dashboard restarts into the firmware it named in `res`, from the install card.
  async function restarts(res) {
    setPhase('restarting');
    chosen = null;
    renderInstall();
    const { version, restartInMs } = res || {};
    await reconnect(version, restartInMs || 2000, installHost, 'Firmware');
  }

  // The firmware from before the last update is still on the dashboard.
  async function goBack() {
    const { version } = state.previous;
    const how = 'It restarts into the firmware from before the last update, which is still on the dashboard. What is newer than that version is gone until you update again, also what protects this page, and it may not know all your settings.';
    if (!(await confirmInstall(version, how, `Go back to firmware ${version}?`))) return;
    let res;
    try {
      res = await api('POST', '/api/update/previous', { version });
    } catch (e) {
      toast(`Not changed: ${e.message}`, 'bad', 8000);
      refresh();
      return;
    }
    await restarts(res);
  }

  let bar = null;
  let barText = null;
  function renderProgress() {
    if (!bar) return;
    bar.style.width = `${Math.round(progress * 100)}%`;
    barText.textContent = progress < 1 ? `Sending… ${Math.round(progress * 100)}%` : 'Checking and installing…';
  }

  function renderInstall() {
    bar = null;
    if (phase === 'uploading') {
      bar = h('div');
      barText = h('p', { class: 'muted' });
      replace(installHost, h('h2', null, 'Installing'),
        h('div', { class: 'progress', role: 'progressbar' }, bar), barText,
        h('p', { class: 'small' }, POWER_NOTE));
      renderProgress();
      return;
    }
    if (phase === 'restarting' && target) return;  // the online card shows it
    if (phase === 'restarting') {
      replace(installHost, restartingView('The firmware'));
      return;
    }
    const input = h('input', { type: 'file', accept: '.bin,application/octet-stream', class: 'hidden', onchange: () => choose(input.files[0]) });
    const parts = [
      h('h2', null, 'Install a file'),
      h('p', { class: 'small muted' }, 'No internet in the car? Download firmware.bin of a newer version on your phone, then choose it here. The file is checked before it is sent.'),
      input,
      h('button', { onclick: () => input.click(), disabled: state && state.uploading }, chosen ? 'Choose another file' : 'Choose file'),
    ];
    if (state && state.uploading) parts.push(h('p', { class: 'small muted' }, 'Another update is running right now.'));
    if (chosen) {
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
        if (defaultPassword()) {
          parts.push(passwordFirst());
        } else {
          parts.push(h('div', { class: 'row end', style: { marginTop: '12px' } },
            h('button', { class: 'primary', onclick: install }, 'Install')));
        }
      }
    }
    if (state && state.previous && !defaultPassword()) {
      parts.push(h('div', { class: 'row between', style: { marginTop: '12px' } },
        h('span', { class: 'small muted' }, `The previous firmware, ${state.previous.version}, is still on the dashboard.`),
        h('button', { class: 'small', onclick: goBack }, `Go back to ${state.previous.version}`)));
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
      ['Storage', `${fmtBytes(dev.fsUsed)} of ${fmtBytes(dev.fsTotal)} used`],
      ['App slots', `running ${state.running}, next update to ${state.next}`],
    ];
    replace(deviceHost,
      h('summary', null, 'Device'),
      h('dl', { class: 'kv small' }, kvRows(rows)),
      h('div', { class: 'row end', style: { marginTop: '12px' } },
        h('button', { class: 'danger', onclick: restart }, 'Restart dashboard')));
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
  return () => { timer(); stopFast(); };
}
