// Network: the dashboard's own Wi-Fi (access point) and, optionally, a home network or
// phone hotspot for internet. Internet is never needed for the dashboard itself.
//
// A device on that other network (`data.ownWifi` false, after logging in) can choose, turn off
// and forget the networks that are saved. Everything with a password, the dashboard's own Wi-Fi
// and its name, and whether the page opens there are only changed on the dashboard's own Wi-Fi,
// so no password crosses that network (dash::wifiChangeNeedsOwnWifi).

import { api, repeat } from '../api.js';
import { ask, field, focusOn, h, kvRows, passwordInput, replace, segmented, switchRow } from '../ui.js';

const MAX_NETWORKS = 3;  // dash::kMaxNetworks
const BACK_ON = 'switch the ignition off and on again';  // how the dashboard's own Wi-Fi comes back

const STA_TEXT = {
  off: 'Not used',
  searching: 'Looking for your networks…',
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

let typedNow = () => false;

/** Something was typed that is not sent to the dashboard yet. It is not kept anywhere: it can be a password. */
export function isDirty() {
  return typedNow();
}

export async function canLeave() {
  if (!isDirty()) return true;
  return ask({ title: 'Leave without saving?', body: 'What you filled in on the Network tab is not kept.', ok: 'Leave', cancel: 'Stay' });
}

export async function mount(view, ctx) {
  const { toast } = ctx;
  let data = null;
  const form = {};       // edited settings
  const editing = new Set();  // the forms with something in them that is not saved: 'page', 'ap'
  let netForm = null;    // the form below the list, while it is open (createNetworkForm)
  let timer = null;
  let drawn = {};        // what each form was drawn from
  let listed = '';       // and the list of networks
  typedNow = () => editing.size > 0 || !!netForm?.typed();

  const statusHost = h('section', { class: 'card' });
  const listHost = h('div', { class: 'stack' });
  const addHost = h('div');
  const addBtn = h('button', { class: 'small', hidden: true, onclick: () => openForm() }, 'Add a network');
  const fullNote = h('p', { class: 'small muted' }, 'Three networks are saved. Remove one to add another.');
  const ownOnlyNote = h('p', { class: 'small muted' });
  const homeHost = h('section', { class: 'card stack' }, listHost, addBtn, fullNote, ownOnlyNote, addHost);
  const pageHost = h('section', { class: 'card' });
  const apForm = h('div', { class: 'stack' });
  const apHost = h('details', { class: 'card' }, h('summary', null, 'Dashboard Wi-Fi'), apForm);
  replace(view, statusHost, homeHost, pageHost, apHost);

  const forms = {
    page: { host: () => pageHost, render: () => renderPage() },
    ap: { host: () => apHost, render: () => renderAp() },
  };

  // `saved`: the form that was just saved. The other one keeps what was typed in it.
  async function refresh({ saved = '', now: atOnce = false } = {}) {
    try {
      data = await api('GET', '/api/wifi');
    } catch (e) {
      replace(statusHost, h('h2', null, 'Status'), h('p', { class: 'muted' }, e.message));
      return;
    }
    renderStatus();
    // What was made again under a finger misses the tap, so only what looks different now.
    const { sta } = data.status;
    const list = JSON.stringify([data.settings, elsewhere(), sta.enabled, sta.ssid, sta.state, signal(sta.rssi), data.status.ap, data.status.hostname]);
    if (atOnce || list !== listed) renderHome();
    listed = list;
    // The forms stay as they are while nothing changed: fields that come and go every few seconds
    // can make a phone open its keyboard.
    const { ap } = data.status;
    const now = JSON.stringify([data.settings, elsewhere(), ap.ip, ap.on]);
    for (const name of Object.keys(forms)) {
      if (now === drawn[name] && name !== saved) continue;
      if (name !== saved && drawn[name] && (editing.has(name) || typing(name))) {
        if (atOnce) forms[name].render();  // with what was typed: the networks above it are others now
        continue;
      }
      drawn[name] = now;
      reset(name);
    }
  }

  function resetForm(name) {
    const s = data.settings;
    const page = s.page || {};
    Object.assign(form, name === 'page' ? { pageOpen: !!page.open, pagePassword: '' }
      : { apSsid: s.ap.ssid, apPassword: '', apMode: s.ap.mode, apMinutes: s.ap.minutes, hostname: s.hostname });
  }

  // In a field: drawing the form again would take it away, and a phone's keyboard with it.
  function typing(name) {
    const at = document.activeElement;
    return !!at && ['INPUT', 'SELECT'].includes(at.tagName) && forms[name].host().contains(at);
  }

  const elsewhere = () => data.ownWifi === false;
  // Where a device on another network goes for what only changes there.
  const toOwnWifi = () => `${data.status.ap.on ? '' : `${BACK_ON}, `}connect to the dashboard's own Wi-Fi (${data.settings.ap.ssid}) and open http://${data.status.ap.ip}/`;

  // Back to the settings the dashboard has.
  function reset(name) {
    editing.delete(name);
    resetForm(name);
    forms[name].render();
  }

  function renderStatus() {
    const st = data.status;
    const sta = st.sta;
    const n = st.ap.clients;
    const rows = [
      ['You are on', elsewhere() ? `${sta.ssid || 'The other network'}, not the dashboard's own Wi-Fi` : 'The dashboard\'s own Wi-Fi'],
      ['Dashboard Wi-Fi', st.ap.on ? `${st.ap.ssid} (${n === 0 ? 'no device' : n === 1 ? '1 device' : `${n} devices`} on it)` : `Off. To turn it on, ${BACK_ON}.`],
      ['Address', `http://${st.ap.ip}/  or  http://${st.hostname}.local/`],
    ];
    if (st.ap.on && st.ap.offInS > 0) rows.push(['Turns off in', `${Math.ceil(st.ap.offInS / 60)} min (if nobody is connected)`]);
    rows.push(['Home network', sta.enabled ? `${STA_TEXT[sta.state] || sta.state}${sta.ssid ? `: ${sta.ssid}` : ''}` : STA_TEXT.off]);
    if (sta.enabled) rows.push(['This page there', (data.settings.page || {}).open ? 'Open, with its password' : 'Closed']);
    if (sta.state === 'connected') {
      rows.push(['Address there', `http://${sta.ip}/  or  http://${st.hostname}.local/`]);
      rows.push(['Signal', `${signal(sta.rssi)} (${sta.rssi} dBm)`]);
    }
    const parts = [h('h2', null, 'Status'), h('dl', { class: 'kv small' }, kvRows(rows))];
    if (sta.enabled && sta.problem) {
      parts.push(h('div', { class: 'banner banner-warn', style: { margin: '12px 0 0' } }, sta.problem,
        sta.waitsForPhones ? ' It tries again when no phone is on the dashboard\'s own Wi-Fi.' : sta.retryInS ? ` Next try in ${sta.retryInS} s.` : ''));
    }
    replace(statusHost, ...parts);
  }

  // ---- the networks to join ----------------------------------------------------------------

  // The dashboard joins the strongest of these, and stays on it until it is gone.
  function networkRow(n) {
    const sta = data.status.sta;
    const here = sta.enabled && sta.ssid === n.ssid;
    const joined = here && sta.state === 'connected';
    let text = n.hasPassword ? 'Saved' : 'Saved, without a password';
    if (joined) text = `Connected, ${signal(sta.rssi).toLowerCase()} signal`;
    else if (here && sta.state === 'connecting') text = STA_TEXT.connecting;
    return h('div', { class: 'item' }, h('div', { class: 'row network' },
      h('div', { class: 'grow' }, h('div', { class: 'title' }, n.ssid, joined ? h('span', { class: 'badge on' }, 'in use') : null),
        h('div', { class: 'sub' }, text)),
      h('div', { class: 'actions' },
        joined ? null : h('button', { class: 'small', 'aria-label': `Connect to ${n.ssid}`, onclick: () => connect(n) }, 'Connect'),
        elsewhere() ? null : h('button', { class: 'small', 'aria-label': `New password for ${n.ssid}`, onclick: () => openForm(n.ssid) }, 'Password'),
        h('button', { class: 'small ghost', 'aria-label': `Remove ${n.ssid}`, onclick: () => remove(n) }, 'Remove'))));
  }

  // The form for a network that is not on the list yet (`saved` ''), or for another password of
  // one that is: { el, ssid, pw }. It is made once, and stays as it is while the list beside it is
  // drawn again.
  function createNetworkForm(saved) {
    const pw = passwordInput({ maxLength: 64, placeholder: 'Empty for an open network' });
    const buttons = (onsave) => h('div', { class: 'row end', style: { marginTop: '12px' } },
      h('button', { onclick: closeForm }, 'Cancel'),
      h('button', { class: 'primary', onclick: onsave }, 'Save and connect'));
    if (saved) {
      return {
        ssid: saved, pw, typed: () => !!pw.input.value,
        el: h('div', { class: 'stack' },
          h('h3', null, `New password for ${saved}`),
          field('Password', pw.el, 'It replaces the saved one, and the dashboard connects with it.'),
          buttons(() => newPassword(saved, pw.input.value))),
      };
    }

    const ssid = h('input', { type: 'text', autocomplete: 'off', autocapitalize: 'off', spellcheck: false, maxLength: 32 });
    const found = h('div');
    const searchBtn = h('button', { class: 'small', onclick: search }, 'Search for networks');

    const result = (n) => h('button', {
      class: 'item ghost', style: { display: 'block', width: '100%', textAlign: 'left', borderRadius: '0' },
      onclick: () => {
        ssid.value = n.ssid;
        pw.input.value = '';
        focusOn(pw.input);
      },
    }, h('div', { class: 'title', style: { color: 'var(--text)' } }, n.ssid, n.open ? h('span', { class: 'badge' }, 'open') : null),
    h('div', { class: 'sub' }, `${signal(n.rssi)} (${n.rssi} dBm)`));

    function show({ running, networks }) {
      searchBtn.disabled = running;
      searchBtn.textContent = running ? 'Searching…' : 'Search for networks';
      replace(found, networks.length ? h('div', { class: 'list', style: { marginTop: '8px' } }, networks.slice(0, 12).map(result))
        : h('p', { class: 'small muted' }, running ? 'Looking for networks…' : 'No networks found.'));
    }

    async function search() {
      let scan = { running: true, networks: [] };
      show(scan);
      try {
        await api('POST', '/api/wifi/scan');
        for (let i = 0; i < 15 && scan.running; i++) {
          await new Promise((r) => setTimeout(r, 1000));
          scan = await api('GET', '/api/wifi/scan');
        }
        show({ running: false, networks: scan.networks });
      } catch (e) {
        toast(e.message, 'bad');
        show({ running: false, networks: [] });
        replace(found);
      }
    }

    return { ssid: '', pw, typed: () => !!(ssid.value || pw.input.value), el: h('div', { class: 'stack' },
      h('h3', null, 'Add a network'),
      field('Network name', ssid, 'Exactly as the network shows it, capitals and spaces too.'),
      h('div', { class: 'row' }, searchBtn),
      found,
      field('Password', pw.el),
      h('details', null,
        h('summary', null, 'Is it the hotspot of a phone?'),
        h('ul', { class: 'small muted' },
          h('li', null, 'The dashboard only has 2.4 GHz. On an iPhone, turn on "Maximize Compatibility" under Personal Hotspot; on Android, choose 2.4 GHz in the hotspot settings.'),
          h('li', null, 'Is it this phone? Save the network here first, then turn the hotspot on and keep its screen open. The dashboard tries again every 20 seconds once your phone has left its Wi-Fi.'),
          h('li', null, `Then open http://${data.status.hostname}.local/ on the phone. The address with numbers is here under Status, as long as the dashboard is on that network.`))),
      buttons(() => add(ssid.value, pw.input.value))) };
  }

  // `saved`: the network that gets another password; '' for a new one.
  function openForm(saved = '') {
    netForm = createNetworkForm(saved);
    renderHome();
    if (saved) focusOn(netForm.pw.input);
  }

  function closeForm() {
    netForm = null;
    renderHome();
  }

  function renderHome() {
    const { enabled, networks } = data.settings.sta;
    const body = [
      h('h2', null, 'Home network or hotspot'),
      h('p', { class: 'small muted' }, 'Optional. With a network that has internet, the dashboard can check for updates later. The dashboard works the same without it, and its own Wi-Fi comes on at every start.'),
    ];
    if (networks.length) {
      body.push(switchRow('Use a home network or hotspot', enabled, use));
      if (enabled) {
        body.push(h('div', { class: 'list' }, networks.map(networkRow)),
          h('p', { class: 'small muted' }, networks.length > 1 ? 'The dashboard joins the strongest of these, and stays on it until it is gone.'
            : 'You can save three: your home network and a hotspot, for example. The dashboard joins the one that is there.'));
      }
    }
    replace(listHost, body);

    // Put there again only when it is something else: that would take the cursor out of it.
    const full = networks.length >= MAX_NETWORKS;
    const off = networks.length > 0 && !enabled;
    const gone = netForm && (netForm.ssid ? !networks.some((n) => n.ssid === netForm.ssid) : full);
    if (gone || off || elsewhere()) netForm = null;
    addBtn.hidden = full || off || elsewhere() || !!netForm;
    fullNote.hidden = !full || off;
    ownOnlyNote.hidden = off || !elsewhere();
    const ownOnly = `To add a network or change a password, ${toOwnWifi()}: no Wi-Fi password crosses this network.`;
    if (ownOnlyNote.textContent !== ownOnly) ownOnlyNote.textContent = ownOnly;
    const el = netForm ? netForm.el : null;
    addHost.hidden = !el;
    if (addHost.firstChild !== el) replace(addHost, el);
  }

  // On another network, this page is on the connection that goes away. `to`: the network the
  // dashboard goes to, '' for none. True when there is nothing to lose, or the user goes on.
  async function mayLeave(to) {
    const sta = data.status.sta;
    if (!elsewhere() || to === sta.ssid) return true;
    const own = `the dashboard's own Wi-Fi (${data.settings.ap.ssid}, http://${data.status.ap.ip}/${data.status.ap.on ? '' : `; it is off now, so ${BACK_ON} first`})`;
    return ask({
      title: to ? `Connect to ${to}?` : `Leave ${sta.ssid}?`,
      body: `The dashboard leaves ${sta.ssid}, so this page loses the connection. ` + (to
        ? `Connect this device to ${to} and open http://${data.status.hostname}.local/ there. If the dashboard cannot join it, it goes back to a saved network that is there; or use ${own}.`
        : `After that, use ${own}.`),
      ok: to ? 'Connect' : 'Leave',
    });
  }

  async function use(on) {
    if (on || await mayLeave('')) {
      await put({ sta: { enabled: on } }, on ? 'The dashboard looks for your networks now.' : 'The home network is no longer used.');
    } else {
      renderHome();  // the switch is on
    }
  }

  const join = (ssid) => api('POST', '/api/wifi/join', { ssid });

  async function connect(n) {
    if (!await mayLeave(n.ssid)) return;
    await send(() => join(n.ssid), `The dashboard connects to ${n.ssid} now.`);
  }

  async function remove(n) {
    const { networks } = data.settings.sta;
    const left = networks.filter((o) => o.ssid !== n.ssid).map((o) => ({ ssid: o.ssid }));
    const inUse = data.status.sta.state === 'connected' && data.status.sta.ssid === n.ssid;
    const ok = inUse && elsewhere() ? await mayLeave('')
      : await ask({ title: `Remove ${n.ssid}?`, body: 'The dashboard forgets this network and its password.', ok: 'Remove', danger: true });
    if (ok) await put({ sta: { enabled: left.length > 0, networks: left } }, `${n.ssid} is removed.`);
  }

  async function add(ssid, password) {
    const { networks } = data.settings.sta;
    if (!ssid.trim()) {
      toast('Enter the name of the network.', 'bad');
      return;
    }
    if (!await mayLeave(ssid)) return;
    // One that is on the list already gets this password, in its place; the others keep theirs.
    const list = networks.map((n) => (n.ssid === ssid ? { ssid, password } : { ssid: n.ssid }));
    if (!networks.some((n) => n.ssid === ssid)) list.push({ ssid, password });
    await send(async () => {
      await api('PUT', '/api/wifi', { sta: { enabled: true, networks: list } });
      await join(ssid);
      netForm = null;
    }, `Saved. The dashboard connects to ${ssid} now.`);
  }

  // An empty field takes the password away, as for a new network: not by mistake.
  async function newPassword(ssid, password) {
    const n = data.settings.sta.networks.find((o) => o.ssid === ssid);
    const ok = password || !n || !n.hasPassword || await ask({
      title: `${ssid} without a password?`,
      body: `The field is empty, so the dashboard saves ${ssid} as an open network and forgets its password.`,
      ok: 'Save',
    });
    if (ok) await add(ssid, password);
  }

  // ---- this page on those networks ---------------------------------------------------------

  function renderPage() {
    const { networks } = data.settings.sta;
    const saved = data.settings.page || {};
    const f = form;
    pageHost.hidden = !networks.length && !saved.open;
    if (elsewhere()) {
      replace(pageHost, h('h2', null, 'This page on your networks'),
        h('p', { class: 'small muted' }, 'It opens on your home network and hotspot, with its password. ' +
          `To turn that off or change the password, ${toOwnWifi()}.`));
      return;
    }
    const open = networks.find((n) => !n.hasPassword);
    const pw = passwordInput({ value: f.pagePassword, maxLength: 64, placeholder: saved.hasPassword ? 'Unchanged (saved)' : 'At least 8 characters',
      oninput: () => { editing.add('page'); f.pagePassword = pw.input.value; } });
    const toggle = switchRow('Open the page from these networks too', f.pageOpen, (on) => { editing.add('page'); f.pageOpen = on; renderPage(); },
      open && !f.pageOpen ? `Not while ${open.ssid} is on the list: it has no password, so anybody can join it.`
        : 'With a password of its own, asked once per device. Off: the page only opens on the dashboard\'s own Wi-Fi.');
    toggle.querySelector('input').disabled = !!open && !f.pageOpen;
    replace(pageHost, h('div', { class: 'stack' },
      h('h2', null, 'This page on your networks'),
      toggle,
      f.pageOpen ? field('Password for the page', pw.el, 'Not your Wi-Fi password. A new one logs every device out. Only use this on networks you trust: the page has no encryption of its own.') : null,
      h('div', { class: 'row end', style: { marginTop: '12px' } },
        h('button', { onclick: () => reset('page') }, 'Reset'),
        h('button', { class: 'primary', onclick: savePage }, 'Save')),
      saved.hasPassword ? h('div', { class: 'row between', style: { marginTop: '12px' } },
        h('span', { class: 'small muted' }, 'Lost a phone, or lent one? Every device has to log in again; the password stays.'),
        h('button', { class: 'small', onclick: logOutEveryDevice }, 'Log out every device')) : null));
  }

  // Every device that logged in has to do it again (POST /api/wifi/logout), only here on the dashboard's own Wi-Fi.
  async function logOutEveryDevice() {
    const ok = await ask({
      title: 'Log out every device?',
      body: 'Every phone and computer that opened this page on your home network or hotspot has to enter the password for the page again. The password stays the same.',
      ok: 'Log out',
    });
    if (ok) await send(() => api('POST', '/api/wifi/logout'), 'Every device is logged out.');
  }

  async function savePage() {
    const f = form;
    if (f.pageOpen && !f.pagePassword && !(data.settings.page || {}).hasPassword) {
      toast('Choose a password for the page.', 'bad');
      return;
    }
    const page = { open: f.pageOpen };
    if (f.pageOpen && f.pagePassword) {
      page.password = f.pagePassword;
      toast('Saving. A new password takes the dashboard a few seconds.', 'info', 5000);
    }
    await put({ page }, f.pageOpen ? 'Saved. The page opens on your networks, with its password.' : 'Saved. The page only opens on the dashboard\'s own Wi-Fi.', 'page');
  }

  // ---- the dashboard's own Wi-Fi -----------------------------------------------------------

  function renderAp() {
    const f = form;
    if (elsewhere()) {
      const s = data.settings;
      replace(apForm,
        h('p', { class: 'small muted' }, `Its name, password and the rest only change on that Wi-Fi: ${toOwnWifi()}.`),
        h('dl', { class: 'kv small' }, kvRows([
          ['Network name', s.ap.ssid],
          ['When is it on', s.ap.mode === 'timeout' ? `After start only, ${s.ap.minutes} min. To get it back, ${BACK_ON}.` : 'Always'],
          ['Name on the network', s.hostname],
        ])));
      return;
    }
    const ssid = h('input', { type: 'text', value: f.apSsid, maxLength: 32, autocomplete: 'off', autocapitalize: 'off', spellcheck: false,
      oninput: () => { editing.add('ap'); f.apSsid = ssid.value; } });
    const pw = passwordInput({ value: f.apPassword, maxLength: 63, placeholder: 'Unchanged', oninput: () => { editing.add('ap'); f.apPassword = pw.input.value; } });
    const minutes = h('input', { type: 'number', inputMode: 'numeric', min: 1, max: 240, value: String(f.apMinutes),
      oninput: () => { editing.add('ap'); f.apMinutes = Number(minutes.value); } });
    const host = h('input', { type: 'text', value: f.hostname, maxLength: 32, autocomplete: 'off', autocapitalize: 'off', spellcheck: false,
      oninput: () => { editing.add('ap'); f.hostname = host.value.toLowerCase(); } });
    replace(apForm,
      h('p', { class: 'small muted' }, 'The network the dashboard makes itself, for this page. Without internet.'),
      field('Network name', ssid),
      field('New password', pw.el, '8 to 63 characters. Leave empty to keep the current one. Forgotten? Switch the ignition on and off five times, each time on for a few seconds, and leave it on the sixth time: the screen then offers a new one.'),
      field('When is it on', segmented([
        { value: 'always', label: 'Always' }, { value: 'timeout', label: 'After start only' },
      ], f.apMode, (m) => { editing.add('ap'); f.apMode = m; renderAp(); })),
      f.apMode === 'timeout' ? field('Minutes after start', minutes, `It stays on while a phone is connected, and for 10 minutes after the last one left. To get it back, ${BACK_ON}.`) : null,
      field('Name on the network', host, `The page is also at http://${f.hostname || 'mx5dash'}.local/ (a to z, 0 to 9 and -).`),
      h('div', { class: 'row end' },
        h('button', { onclick: () => reset('ap') }, 'Reset'),
        h('button', { class: 'primary', onclick: () => saveAp() }, 'Save')));
  }

  async function saveAp() {
    const f = form;
    const patch = { ap: { ssid: f.apSsid, mode: f.apMode, minutes: f.apMinutes }, hostname: f.hostname };
    if (f.apPassword) patch.ap.password = f.apPassword;
    const s = data.settings;
    const drops = f.apSsid !== s.ap.ssid || !!f.apPassword;
    if (drops) {
      const ok = await ask({
        title: 'Change the dashboard Wi-Fi?',
        body: 'Your phone loses the connection. Connect again to the new name with the new password, then open this page again.',
        ok: 'Change',
      });
      if (!ok) return;
    }
    await put(patch, drops ? 'Saved. Connect your phone to the new Wi-Fi.' : 'Saved.', 'ap');
  }

  // A new password for the page keeps the dashboard busy for seconds (net::setPagePassword).
  const put = (patch, message, saved) => send(() => api('PUT', '/api/wifi', patch,
    patch.page && patch.page.password ? { timeout: 60000 } : {}), message, saved);

  // What is typed on while it is on its way would be gone when the form is drawn again, and a second tap would send it twice.
  async function send(request, message, saved = '') {
    const hosts = [listHost, addHost, pageHost, apForm];
    for (const el of hosts) el.inert = true;
    try {
      await request();
      toast(message, 'ok', 5000);
      await refresh({ saved, now: true });
    } catch (e) {
      toast(e.message, 'bad', 6000);
    } finally {
      for (const el of hosts) el.inert = false;
    }
  }

  await refresh();
  timer = repeat(() => (document.visibilityState === 'visible' ? refresh() : null), 3000);
  return () => timer();
}
