// Update: install a firmware file (.bin) from the phone, with a check before the upload,
// two confirmations, progress and the result after the restart. Also device information.

import { api, upload, waitForDashboard } from '../api.js';
import { checkFirmware, compareVersions } from '../model/firmware.js';
import { ask, fmtBytes, fmtDuration, h, replace } from '../ui.js';

export async function mount(view, ctx) {
  const { toast } = ctx;
  let state = null;
  let info = null;
  let chosen = null;   // { file, check }
  let phase = 'idle';  // idle | uploading | restarting
  let progress = 0;
  let timer = null;

  const resultHost = h('div');
  const installHost = h('section', { class: 'card' });
  const deviceHost = h('details', { class: 'card' });
  replace(view, resultHost, installHost, deviceHost);

  async function refresh() {
    try {
      [state, info] = await Promise.all([api('GET', '/api/update'), api('GET', '/api/info')]);
    } catch (e) {
      if (phase === 'idle') replace(installHost, h('h2', null, 'Firmware'), h('p', { class: 'muted' }, e.message));
      return;
    }
    renderResult();
    if (phase === 'idle') renderInstall();
    renderDevice();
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

  async function install() {
    const v = chosen.check.id.version;
    const cmp = compareVersions(v, state.version);
    const first = await ask({
      title: `Install firmware ${v}?`,
      body: h('div', null,
        h('p', { class: 'muted' }, `The dashboard now runs ${state.version}. ${cmp < 0 ? 'This file is OLDER. ' : (cmp === 0 ? 'This is the same version. ' : '')}It installs the file and restarts.`),
        h('p', { class: 'muted' }, 'The current firmware is kept: if the new one does not start properly, the dashboard goes back to it by itself. Your settings stay.')),
      ok: 'Continue',
    });
    if (!first) return;
    const second = await ask({
      title: 'Keep the power on',
      body: h('div', null,
        h('p', null, h('strong', null, "Keep the ignition on and don't disconnect power"), ' until the dashboard has restarted, about a minute.'),
        h('p', { class: 'muted' }, 'Keep this page open and your phone near the car. If the power does go off, the dashboard starts the old firmware.')),
      ok: 'Start the update',
    });
    if (!second) return;

    phase = 'uploading';
    progress = 0;
    renderInstall();
    let res;
    try {
      res = await upload('/api/update', chosen.file, (p) => { progress = p; renderProgress(); });
    } catch (e) {
      phase = 'idle';
      toast(`Not installed: ${e.message}`, 'bad', 8000);
      renderInstall();
      return;
    }
    phase = 'restarting';
    renderInstall();
    let after;
    try {
      await new Promise((r) => setTimeout(r, (res && res.restartInMs) || 2000));
      after = await waitForDashboard({ path: '/api/update' });
    } catch (e) {
      phase = 'idle';
      chosen = null;
      replace(installHost, h('h2', null, 'Firmware'), h('div', { class: 'banner banner-warn', style: { margin: 0 } }, e.message));
      return;
    }
    phase = 'idle';
    chosen = null;
    if (after.version === res.version) toast(`The dashboard runs ${after.version} now.`, 'ok', 6000);
    await refresh();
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
        h('p', { class: 'small' }, "Keep the ignition on and don't disconnect power. Keep this page open."));
      renderProgress();
      return;
    }
    if (phase === 'restarting') {
      replace(installHost, h('h2', null, 'Restarting'),
        h('p', { class: 'muted' }, 'The firmware is installed. The dashboard restarts and tries it out. This page reconnects by itself.'),
        h('p', { class: 'small muted' }, 'If your phone moved to another Wi-Fi, connect it to the dashboard Wi-Fi again.'));
      return;
    }
    const input = h('input', { type: 'file', accept: '.bin,application/octet-stream', class: 'hidden', onchange: () => choose(input.files[0]) });
    const parts = [
      h('h2', null, 'Install firmware'),
      h('p', { class: 'small muted' }, 'Choose firmware.bin of a newer dashboard version on your phone. The file is checked before it is sent.'),
      input,
      h('button', { onclick: () => input.click(), disabled: state && state.uploading }, chosen ? 'Choose another file' : 'Choose file'),
    ];
    if (state && state.uploading) parts.push(h('p', { class: 'small muted' }, 'Another phone is sending an update right now.'));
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
        parts.push(h('div', { class: 'row end', style: { marginTop: '12px' } },
          h('button', { class: 'primary', onclick: install }, 'Install')));
      }
    }
    replace(installHost, h('div', { class: 'stack' }, parts));
  }

  function renderDevice() {
    const open = deviceHost.open;
    const fw = info.firmware;
    const dev = info.device;
    const rows = [
      ['Firmware', fw.version],
      ['Built', fw.built],
      ['Platform', `ESP-IDF ${fw.idf}, Arduino ${fw.arduino}`],
      ['Chip', dev.chip],
      ['Running for', fmtDuration(dev.uptimeS)],
      ['Free memory', `${fmtBytes(dev.heapFree)} (lowest ${fmtBytes(dev.heapMin)}), PSRAM ${fmtBytes(dev.psramFree)}`],
      ['Storage', `${fmtBytes(dev.fsUsed)} of ${fmtBytes(dev.fsTotal)} used`],
      ['App slots', `running ${state.running}, next update to ${state.next}`],
    ];
    replace(deviceHost,
      h('summary', null, 'Device'),
      h('dl', { class: 'kv small' }, rows.flatMap(([k, v]) => [h('dt', null, k), h('dd', null, v)])),
      h('div', { class: 'row end', style: { marginTop: '12px' } },
        h('button', { class: 'danger', onclick: restart }, 'Restart dashboard')));
    deviceHost.open = open;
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
  timer = setInterval(() => { if (phase === 'idle' && document.visibilityState === 'visible') refresh(); }, 5000);
  return () => clearInterval(timer);
}
