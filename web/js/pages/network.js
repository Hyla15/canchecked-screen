// Network: the dashboard's own Wi-Fi (access point) and, optionally, a home network or
// phone hotspot for internet. Internet is never needed for the dashboard itself.
//
// A device on that other network (`data.ownWifi` false, after logging in) can choose the network
// too, and change the dashboard's own Wi-Fi with the page's password; whether the page opens there
// is only changed on the dashboard's own Wi-Fi (dash::wifiChangeNeeds).

import { api, repeat } from '../api.js';
import { ask, field, focusOn, h, kvRows, passwordInput, replace, segmented, switchRow } from '../ui.js';

const STA_TEXT = {
  off: 'Not used',
  connecting: 'Connecting…',
  connected: 'Connected',
  waiting: 'Not connected, trying again soon',
};

function signal(rssi) {
  if (rssi >= -55) return 'Excellent';
  if (rssi >= -67) return 'Good';
  if (rssi >= -75) return 'Fair';
  return 'Weak';
}

export async function mount(view, ctx) {
  const { toast } = ctx;
  let data = null;
  let form = null;       // edited settings
  let editing = false;
  let scan = null;
  let timer = null;
  let staPasswordInput = null;

  const statusHost = h('section', { class: 'card' });
  const homeHost = h('section', { class: 'card' });
  const apHost = h('details', { class: 'card' });
  replace(view, statusHost, homeHost, apHost);

  async function refresh({ saved = false } = {}) {
    try {
      data = await api('GET', '/api/wifi');
    } catch (e) {
      replace(statusHost, h('h2', null, 'Status'), h('p', { class: 'muted' }, e.message));
      return;
    }
    const busy = editing || (!saved && typing());
    if (!busy) resetForm();
    renderStatus();
    if (!busy) {
      renderHome();
      renderAp();
    }
  }

  function resetForm() {
    const s = data.settings;
    const page = s.page || {};
    form = {
      pageOpen: !!page.open, pagePassword: '',
      confirmPassword: '', apSsid: s.ap.ssid, apPassword: '', apMode: s.ap.mode, apMinutes: s.ap.minutes,
      staEnabled: s.sta.enabled, staSsid: s.sta.ssid, staPassword: '', hostname: s.hostname,
    };
  }

  function edit() {
    editing = true;
  }

  // In a field: drawing the form again would take it away, and a phone's keyboard with it.
  function typing() {
    const at = document.activeElement;
    return !!at && ['INPUT', 'SELECT'].includes(at.tagName) && (homeHost.contains(at) || apHost.contains(at));
  }

  const elsewhere = () => data.ownWifi === false;

  // Back to the settings the dashboard has.
  function reset() {
    editing = false;
    resetForm();
    renderHome();
    renderAp();
  }

  function renderStatus() {
    const st = data.status;
    const sta = st.sta;
    const n = st.ap.clients;
    const rows = [
      ['You are on', elsewhere() ? `${sta.ssid || 'The other network'}, not the dashboard's own Wi-Fi` : 'The dashboard\'s own Wi-Fi'],
      ['Dashboard Wi-Fi', st.ap.on ? `${st.ap.ssid} (${n === 0 ? 'no device' : n === 1 ? '1 device' : `${n} devices`} on it)` : 'Off'],
      ['Address', `http://${st.ap.ip}/  or  http://${st.hostname}.local/`],
    ];
    if (st.ap.on && st.ap.offInS > 0) rows.push(['Turns off in', `${Math.ceil(st.ap.offInS / 60)} min (if nobody is connected)`]);
    rows.push(['Home network', sta.enabled ? `${STA_TEXT[sta.state] || sta.state}${sta.ssid ? `: ${sta.ssid}` : ''}` : STA_TEXT.off]);
    if (sta.enabled) rows.push(['This page there', (data.settings.page || {}).open ? 'Open, with its password' : 'Closed']);
    if (sta.state === 'connected') {
      rows.push(['Address there', `http://${sta.ip}/`]);
      rows.push(['Signal', `${signal(sta.rssi)} (${sta.rssi} dBm)`]);
    }
    const parts = [h('h2', null, 'Status'), h('dl', { class: 'kv small' }, kvRows(rows))];
    if (sta.enabled && sta.problem) {
      parts.push(h('div', { class: 'banner banner-warn', style: { margin: '12px 0 0' } }, sta.problem,
        sta.retryInS ? ` Next try in ${sta.retryInS} s.` : ''));
    }
    if (st.ap.defaultPassword) {
      parts.push(h('div', { class: 'banner banner-info', style: { margin: '12px 0 0' } },
        'The dashboard Wi-Fi still has its default password. Anyone near the car who knows it can change the settings: set your own under Dashboard Wi-Fi below.'));
    }
    replace(statusHost, ...parts);
  }

  async function startScan() {
    scan = { running: true, networks: [] };
    renderHome();
    try {
      await api('POST', '/api/wifi/scan');
      for (let i = 0; i < 15; i++) {
        await new Promise((r) => setTimeout(r, 1000));
        scan = await api('GET', '/api/wifi/scan');
        if (!scan.running) break;
      }
    } catch (e) {
      toast(e.message, 'bad');
      scan = null;
    }
    renderHome();
  }

  // Whether this page also opens on the home network or hotspot.
  function pageAccess(f) {
    const saved = data.settings.page || {};
    if (elsewhere()) {
      return h('p', { class: 'small muted' }, 'This page also opens on that network, with its password. ' +
        `To turn that off or change the password, connect to the dashboard's own Wi-Fi (${data.settings.ap.ssid}) and open http://${data.status.ap.ip}/.`);
    }
    const sameNetwork = f.staSsid === data.settings.sta.ssid && data.settings.sta.hasPassword;
    const secured = !!f.staPassword || sameNetwork;
    const pw = passwordInput({ value: f.pagePassword, maxLength: 64, placeholder: saved.hasPassword ? 'Unchanged (saved)' : 'At least 8 characters',
      oninput: () => { edit(); f.pagePassword = pw.input.value; } });
    const toggle = switchRow('Open the page from this network too', f.pageOpen, (on) => { edit(); f.pageOpen = on; renderHome(); },
      secured || f.pageOpen ? 'With a password of its own, asked once per device. Off: the page only opens on the dashboard\'s own Wi-Fi.'
        : 'Only on a network with a Wi-Fi password: anybody can join one without.');
    toggle.querySelector('input').disabled = !secured && !f.pageOpen;
    if (!f.pageOpen) return [toggle];
    return [toggle, field('Password for the page', pw.el, 'Not your Wi-Fi password. A new one logs every device out. Only use this on a network you trust: the page has no encryption of its own.')];
  }

  function renderHome() {
    const f = form;
    const hasPassword = data.settings.sta.hasPassword && f.staSsid === data.settings.sta.ssid;
    const ssid = h('input', { type: 'text', value: f.staSsid, autocomplete: 'off', autocapitalize: 'off', spellcheck: false, maxLength: 32,
      oninput: () => { edit(); f.staSsid = ssid.value; } });
    const pw = passwordInput({ value: f.staPassword, maxLength: 64,
      placeholder: hasPassword ? 'Unchanged (saved)' : 'Empty for an open network',
      oninput: () => {
        edit();
        const had = !!f.staPassword;
        f.staPassword = pw.input.value;
        if (had !== !!f.staPassword) replace(accessHost, pageAccess(f));  // only with a Wi-Fi password
      } });
    staPasswordInput = pw.input;
    const accessHost = h('div', { class: 'stack' }, pageAccess(f));

    const scanList = h('div');
    if (scan) {
      if (scan.running && !scan.networks.length) scanList.append(h('p', { class: 'small muted' }, 'Looking for networks…'));
      else if (!scan.networks.length) scanList.append(h('p', { class: 'small muted' }, 'No networks found.'));
      else {
        scanList.append(h('div', { class: 'list', style: { marginTop: '8px' } }, scan.networks.slice(0, 12).map((n) => h('button', {
          class: 'item ghost', style: { display: 'block', width: '100%', textAlign: 'left', borderRadius: '0' },
          onclick: () => { edit(); f.staSsid = n.ssid; f.staPassword = ''; renderHome(); focusOn(staPasswordInput); },
        }, h('div', { class: 'title', style: { color: 'var(--text)' } }, n.ssid, n.open ? h('span', { class: 'badge' }, 'open') : null),
        h('div', { class: 'sub' }, `${signal(n.rssi)} (${n.rssi} dBm)`)))));
      }
    }

    const body = [
      h('h2', null, 'Home network or hotspot'),
      h('p', { class: 'small muted' }, 'Optional. With a network that has internet, the dashboard can check for updates later. The dashboard works the same without it, and its own Wi-Fi stays available.'),
      switchRow('Use a home network or hotspot', f.staEnabled, (on) => { edit(); f.staEnabled = on; renderHome(); }),
    ];
    if (f.staEnabled) {
      body.push(
        field('Network name', ssid),
        h('div', { class: 'row' }, h('button', { class: 'small', disabled: scan && scan.running, onclick: startScan }, scan && scan.running ? 'Searching…' : 'Search for networks')),
        scanList,
        field('Password', pw.el),
        h('p', { class: 'small muted' }, 'The dashboard uses the same radio channel as that network, so its own Wi-Fi may hop to another channel. Phones reconnect by themselves.'),
        accessHost);
    }
    body.push(h('div', { class: 'row end', style: { marginTop: '12px' } },
      h('button', { onclick: reset }, 'Reset'),
      h('button', { class: 'primary', onclick: () => saveHome() }, 'Save')));
    replace(homeHost, h('div', { class: 'stack' }, body));
  }

  async function saveHome() {
    const f = form;
    const patch = { sta: { enabled: f.staEnabled } };
    if (f.staEnabled) {
      if (!f.staSsid.trim()) {
        toast('Enter the name of the network.', 'bad');
        return;
      }
      patch.sta.ssid = f.staSsid;
      if (f.staPassword) patch.sta.password = f.staPassword;
    }
    if (elsewhere()) {
      // The connection this page is using is the one that changes.
      const now = data.settings.sta;
      const same = f.staEnabled && f.staSsid === now.ssid && !f.staPassword;
      if (!same && !await ask({
        title: f.staEnabled ? `Connect to ${f.staSsid}?` : `Leave ${now.ssid}?`,
        body: `The dashboard leaves ${now.ssid}, so this page loses the connection. ${f.staEnabled
          ? `Connect this device to ${f.staSsid} and open http://${data.status.hostname}.local/ there. If that does not work`
          : 'After that'}, use the dashboard's own Wi-Fi (${data.settings.ap.ssid}, http://${data.status.ap.ip}/).`,
        ok: f.staEnabled ? 'Connect' : 'Leave',
      })) return;
    } else if (f.staEnabled) {
      if (f.pageOpen && !f.pagePassword && !(data.settings.page || {}).hasPassword) {
        toast('Choose a password for the page.', 'bad');
        return;
      }
      patch.page = { open: f.pageOpen };
      if (f.pageOpen && f.pagePassword) patch.page.password = f.pagePassword;
    }
    await put(patch, f.staEnabled ? 'Saved. The dashboard connects to that network now.' : 'Saved. The home network is no longer used.');
  }

  function renderAp() {
    const f = form;
    const ssid = h('input', { type: 'text', value: f.apSsid, maxLength: 32, autocapitalize: 'off', spellcheck: false,
      oninput: () => { edit(); f.apSsid = ssid.value; } });
    const pw = passwordInput({ value: f.apPassword, maxLength: 63, placeholder: 'Unchanged', oninput: () => { edit(); f.apPassword = pw.input.value; } });
    const minutes = h('input', { type: 'number', inputMode: 'numeric', min: 1, max: 240, value: String(f.apMinutes),
      oninput: () => { edit(); f.apMinutes = Number(minutes.value); } });
    const confirm = passwordInput({ value: f.confirmPassword, maxLength: 64, autocomplete: 'current-password',
      oninput: () => { edit(); f.confirmPassword = confirm.input.value; } });
    const host = h('input', { type: 'text', value: f.hostname, maxLength: 32, autocapitalize: 'off', spellcheck: false,
      oninput: () => { edit(); f.hostname = host.value.toLowerCase(); } });
    replace(apHost,
      h('summary', null, 'Dashboard Wi-Fi'),
      h('div', { class: 'stack' },
        h('p', { class: 'small muted' }, 'The network the dashboard makes itself, for this page. Without internet.'),
        field('Network name', ssid),
        field('New password', pw.el, '8 to 63 characters. Leave empty to keep the current one.'),
        field('When is it on', segmented([
          { value: 'always', label: 'Always' }, { value: 'timeout', label: 'After start only' },
        ], f.apMode, (m) => { edit(); f.apMode = m; renderAp(); })),
        f.apMode === 'timeout' ? field('Minutes after start', minutes, 'It stays on while a phone is connected. The serial console command "wifi reset" brings it back.') : null,
        field('Name on the network', host, `The page is also at http://${f.hostname || 'mx5dash'}.local/ (a to z, 0 to 9 and -).`),
        elsewhere() ? field('Password for this page', confirm.el, 'The one you logged in with. Needed here because this Wi-Fi is the way back in.') : null,
        h('div', { class: 'row end' },
          h('button', { onclick: reset }, 'Reset'),
          h('button', { class: 'primary', onclick: () => saveAp() }, 'Save'))));
  }

  async function saveAp() {
    const f = form;
    const patch = { ap: { ssid: f.apSsid, mode: f.apMode, minutes: f.apMinutes }, hostname: f.hostname };
    if (f.apPassword) patch.ap.password = f.apPassword;
    if (elsewhere()) {
      if (!f.confirmPassword) {
        toast('Enter the password for this page.', 'bad');
        return;
      }
      patch.pagePassword = f.confirmPassword;
    }
    const s = data.settings;
    const drops = !elsewhere() && (f.apSsid !== s.ap.ssid || !!f.apPassword);
    if (drops) {
      const ok = await ask({
        title: 'Change the dashboard Wi-Fi?',
        body: 'Your phone loses the connection. Connect again to the new name with the new password, then open this page again.',
        ok: 'Change',
      });
      if (!ok) return;
    }
    await put(patch, drops ? 'Saved. Connect your phone to the new Wi-Fi.' : 'Saved.');
  }

  async function put(patch, message) {
    try {
      await api('PUT', '/api/wifi', patch);
      toast(message, 'ok', 5000);
      editing = false;
      await refresh({ saved: true });
    } catch (e) {
      toast(e.message, 'bad', 6000);
    }
  }

  await refresh();
  timer = repeat(() => (document.visibilityState === 'visible' ? refresh() : null), 3000);
  return () => timer();
}
