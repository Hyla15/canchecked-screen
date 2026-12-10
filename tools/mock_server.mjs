// Stand-in for the dashboard, to work on the web interface without the hardware:
//
//   node tools/mock_server.mjs [port]      (default 8466) then open http://localhost:8466/
//
// Serves web/ and answers the same API with made-up but consistent data: moving values over
// the WebSocket, pages, layouts with approximate positions, Wi-Fi settings and a firmware
// update that "restarts" for a few seconds. No dependencies.

import { createHash } from 'node:crypto';
import { readFile } from 'node:fs/promises';
import { createServer } from 'node:http';
import { extname, join, normalize, resolve, sep } from 'node:path';
import { fileURLToPath } from 'node:url';
import { checkFirmware, compareVersions } from '../web/js/model/firmware.js';

const ROOT = resolve(fileURLToPath(new URL('..', import.meta.url)));
const WEB = join(ROOT, 'web');
const PORT = Number(process.argv[2]) || 8466;
const TYPES = { '.html': 'text/html; charset=utf-8', '.css': 'text/css; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.mjs': 'text/javascript; charset=utf-8', '.json': 'application/json', '.svg': 'image/svg+xml' };

const CHANNELS = [
  ['rpm', 'RPM', '', 0], ['tps', 'TPS', '%', 0], ['map', 'MAP', 'kPa', 0], ['clt', 'CLT', '°C', 0],
  ['iat', 'IAT', '°C', 0], ['afr', 'AFR', '', 1], ['lambda', 'Lambda', 'λ', 2], ['afr_target', 'AFR tgt', '', 1],
  ['batt', 'Batt', 'V', 1], ['ign_adv', 'Ign', '°', 1], ['oil_press', 'Oil P', 'kPa', 0], ['oil_temp', 'Oil T', '°C', 0],
  ['fuel_press', 'Fuel P', 'kPa', 0], ['egt1', 'EGT', '°C', 0], ['gear', 'Gear', '', 0], ['speed', 'Speed', 'km/h', 0],
  ['protection_flags', 'Prot', '', 0],
].map(([id, label, unit, decimals]) => ({ id, label, unit, decimals }));

const mapping = JSON.parse(await readFile(join(ROOT, 'profiles/me442/mapping.json'), 'utf8'));
const signalsText = await readFile(join(ROOT, 'profiles/me442/signals.json'), 'utf8');
const mapped = new Set(Object.keys(mapping.channels || {}));

// Positions on the 466 x 466 round screen (approximate; the dashboard computes the real ones).
const LAYOUTS = [
  {
    id: 'big1small4', name: 'One big + four small', description: 'A large main value with an optional bar, and up to four smaller values.',
    slots: [['big', 'big', ['rpm']], ['small1', 'value', ['clt']], ['small2', 'value', ['afr', 'lambda']], ['small3', 'value', ['batt']], ['small4', 'value', ['oil_temp', 'iat']]],
    rects: [[78, 70, 310, 160], [78, 240, 150, 74], [238, 240, 150, 74], [98, 322, 130, 70], [238, 322, 130, 70]],
    settings: [
      { key: 'bigBar', label: 'Bar under the main value', type: 'bool', default: 1, min: 0, max: 1 },
      { key: 'barMin', label: 'Bar start', type: 'int', default: 0, min: -100000, max: 100000 },
      { key: 'barMax', label: 'Bar end', type: 'int', default: 7500, min: -100000, max: 100000 },
    ],
  },
  {
    id: 'grid6', name: 'Grid', description: 'Six equal cells; fewer values get bigger cells.',
    slots: [['cell1', 'value', ['rpm']], ['cell2', 'value', ['clt']], ['cell3', 'value', ['afr', 'lambda']], ['cell4', 'value', ['batt']], ['cell5', 'value', ['oil_temp']], ['cell6', 'value', ['oil_press', 'iat']]],
    rects: [[70, 70, 160, 104], [236, 70, 160, 104], [70, 180, 160, 104], [236, 180, 160, 104], [70, 290, 160, 104], [236, 290, 160, 104]],
    settings: [],
  },
];

const rect = ([x, y, w, h]) => ({ x, y, w, h });
const screenInfo = () => ({ w: 466, h: 466, round: true });

const state = {
  gen: 1, pg: 1, demo: true, rx: 0, started: Date.now(), downUntil: 0,
  device: { brightness: 200, rotation: 0, width: 466, height: 466, round: true, panel: 'co5300' },
  screen: {
    schema: 1,
    values: CHANNELS.filter((c) => mapped.has(c.id)).map((c) => ({ key: c.id })),
    pages: [{ layout: 'big1small4', assign: 'auto', settings: {} }, { layout: 'grid6', assign: 'auto', settings: {} }],
    activePage: 0, pixelShift: true, refresh: 5,
    theme: { background: '#000000', value: '#FFFFFF', label: '#808080', unit: '#BDBDBD', bar: '#9C9C9C' },
  },
  wifi: {
    ap: { ssid: 'MX5-Dash', password: 'mx5dashboard', mode: 'always', minutes: 10 },
    sta: { enabled: false, ssid: '', password: '' }, hostname: 'mx5dash',
  },
  scan: { running: false, at: 0, networks: [] },
  update: { version: '0.4.0-dev', built: '2026-12-10 21:04', pendingUntil: 0, last: null, from: null },
  // Online update: a release "on GitHub", reachable once the mock has internet (Network tab:
  // home network "Home"). Set MOCK_RELEASE=none to see "no release yet".
  online: { state: 'idle', checkedAt: 0, until: 0, received: 0, message: '', manual: false },
};

function catalog() {
  const values = [];
  for (const c of CHANNELS) {
    if (!mapped.has(c.id)) continue;
    const m = mapping.channels[c.id];
    values.push({ key: c.id, label: c.label, unit: c.unit, decimals: c.decimals, available: true, channel: true, msg: m.msg, ext: !!m.ext, signal: m.signal });
  }
  for (const v of state.screen.values) {
    if (v.key.includes(':') && !values.some((x) => x.key === v.key)) {
      const [, id, name] = /^(x?\d+):(.+)$/.exec(v.key) || [];
      values.push({
        key: v.key, label: v.key.split(':')[1], unit: '', decimals: 0, available: true, channel: false,
        msg: Number(String(id).replace('x', '')), ext: String(id).startsWith('x'), signal: name,
      });
    }
  }
  return values;
}

function assign(layout, page) {
  const cat = catalog();
  const keys = new Array(layout.slots.length).fill('');
  if (Array.isArray(page.assign)) {
    page.assign.slice(0, keys.length).forEach((k, i) => { keys[i] = cat.some((c) => c.key === k) ? k : ''; });
    return keys;
  }
  const candidates = state.screen.values.filter((v) => v.enabled !== false && cat.some((c) => c.key === v.key)).map((v) => v.key);
  const taken = new Set();
  layout.slots.forEach(([, , pref], i) => {
    const k = pref.find((p) => candidates.includes(p) && !taken.has(p));
    if (k) { keys[i] = k; taken.add(k); }
  });
  layout.slots.forEach((_, i) => {
    if (keys[i]) return;
    const k = candidates.find((c) => !taken.has(c));
    if (k) { keys[i] = k; taken.add(k); }
  });
  return keys;
}

function preview(cfg, index) {
  const page = cfg.pages[index];
  const layout = LAYOUTS.find((l) => l.id === page.layout) || LAYOUTS[0];
  const saved = state.screen;
  state.screen = cfg;  // assign() reads the value list of the config being previewed
  const keys = assign(layout, page);
  state.screen = saved;
  const cat = catalog();
  return {
    screen: screenInfo(), fallback: layout.id !== page.layout, layout: layout.id,
    slots: layout.slots.map(([name, kind], i) => {
      const o = { name, kind };
      if (keys[i]) {
        const entry = cat.find((c) => c.key === keys[i]);
        const ov = cfg.values.find((v) => v.key === keys[i]) || {};
        o.rect = rect(layout.rects[i]);
        o.key = keys[i];
        o.label = ov.label || entry.label;
        o.unit = ov.unit ?? entry.unit;
        o.available = true;
      }
      return o;
    }),
    status: { x: 213, y: 410, w: 40, h: 20 },
  };
}

function fakeValues(t) {
  const s = t / 1000;
  return {
    rpm: 900 + 3000 * (1 + Math.sin(s / 2)), tps: 50 + 45 * Math.sin(s / 2), map: 30 + 60 * (1 + Math.sin(s / 2)) / 2,
    clt: 88 + 2 * Math.sin(s / 20), iat: 31 + Math.sin(s / 15), afr: 14.7 + 1.5 * Math.sin(s * 1.3), lambda: 1 + 0.1 * Math.sin(s * 1.3),
    afr_target: 14.7, batt: 13.8 + 0.2 * Math.sin(s), ign_adv: 18 + 6 * Math.sin(s / 2), oil_press: 300 + 150 * Math.sin(s / 2),
    oil_temp: 95 + 3 * Math.sin(s / 30), fuel_press: 300, egt1: 650 + 100 * Math.sin(s / 3), gear: 3, speed: 80 + 20 * Math.sin(s / 5), protection_flags: 0,
  };
}

function liveValues(t) {
  const s = t / 1000;
  const fake = fakeValues(t);
  return catalog().map((c) => {
    if (!state.demo) return null;
    const v = fake[c.key] ?? (Math.sin(s) * 100);
    return Number(v.toFixed(Math.min(4, c.decimals + 1)));
  });
}

// ---- CAN frames for the sniffer: the demo values encoded with signals.json ----------------

const signalsLayer = JSON.parse(signalsText);
const channelOfSignal = new Map(Object.entries(mapping.channels || {}).map(([ch, m]) => [`${m.msg}:${m.signal}`, ch]));
const frameState = new Map(); // id -> { n, firstMs }
let framesResetAt = Date.now();

function encodeIntel(bytes, sig, value) {
  let raw = Math.round((value - sig.offset) / sig.factor);
  const max = 2 ** sig.len;
  if (sig.signed && raw < 0) raw += max;
  raw = Math.max(0, Math.min(max - 1, raw));
  for (let k = 0; k < sig.len; k++) {
    const pos = sig.start + k;
    if (Math.floor(raw / 2 ** k) % 2) bytes[pos >> 3] |= 1 << (pos & 7);
  }
}

function mockFrames() {
  const now = Date.now();
  const fake = fakeValues(now); // the mock "car" is always on the bus
  const s = now / 1000;
  const frames = [];
  for (const m of signalsLayer.messages) {
    const hz = m.id === 0x340 ? 10 : 50;
    const bytes = new Array(m.dlc).fill(0);
    for (const sig of m.signals) {
      const ch = channelOfSignal.get(`${m.id}:${sig.name}`);
      let v = ch !== undefined ? fake[ch] : null;
      if (sig.name === 'EPS_Ev_Msk') v = Math.floor(s / 4) % 3 === 2 ? 2 : 0; // oil pressure now and then
      if (v === null || v === undefined) v = (sig.min ?? 0) + Math.abs(Math.sin(s / 7 + sig.start)) * 10;
      encodeIntel(bytes, sig, v);
    }
    const st = frameState.get(m.id) || { firstMs: Math.max(framesResetAt, state.started) };
    frameState.set(m.id, st);
    frames.push({
      id: m.id, ext: !!m.ext, dlc: m.dlc,
      data: bytes.map((b) => b.toString(16).toUpperCase().padStart(2, '0')).join(''),
      hz, n: Math.floor((now - st.firstMs) / 1000 * hz), age: Math.floor(Math.random() * 1000 / hz),
    });
  }
  frames.push({ id: 0x7E8, ext: false, dlc: 3, data: '0241' + (Math.floor(s) % 256).toString(16).toUpperCase().padStart(2, '0'), hz: 1, n: Math.floor((now - framesResetAt) / 1000), age: 400 });
  frames.sort((a, b) => (a.ext - b.ext) || (a.id - b.id));
  return { now: now - state.started, ids: frames.length, untracked: 0, rx: frames.reduce((t, f) => t + f.n, 0), frames };
}

function live() {
  const now = Date.now();
  state.rx += state.demo ? 0 : 0;
  return JSON.stringify({
    t: 'live', gen: state.gen, pg: state.pg, page: state.screen.activePage, pages: state.screen.pages.length,
    up: Math.floor((now - state.started) / 1000),
    can: { state: 'running', kbps: 500, lo: false, rx: state.rx, data: false }, demo: state.demo, v: liveValues(now),
    ...(state.online.state === 'available' ? { upd: MOCK_RELEASE.version } : {}),
  });
}

function wifiStatus() {
  const w = state.wifi;
  const sta = { enabled: w.sta.enabled, state: 'off', ssid: w.sta.ssid, ip: '', rssi: 0, problem: '', retryInS: 0 };
  if (w.sta.enabled) {
    if (w.sta.ssid === 'Home') Object.assign(sta, { state: 'connected', ip: '192.168.1.57', rssi: -61 });
    else Object.assign(sta, { state: 'waiting', problem: `Network '${w.sta.ssid}' not found. Is it on and in range?`, retryInS: 24 });
  }
  return {
    ap: { on: true, ssid: w.ap.ssid, ip: '192.168.4.1', clients: 1, offInS: 0, defaultPassword: w.ap.password === 'mx5dashboard' },
    sta, channel: 1, hostname: w.hostname,
  };
}

const MOCK_RELEASE = {
  version: '0.4.0', name: 'Sniffer, bit alerts and online updates', published: '2026-12-10T20:15:00Z', size: 1619271, sha256: true,
  notes: '## What is new\n- CAN sniffer on the new CAN tab\n- Alerts on single bits, such as the protection flags\n- Updates from GitHub',
};

function hasInternet() {
  return wifiStatus().sta.state === 'connected';
}

function onlineState() {
  const o = state.online;
  const now = Date.now();
  const release = process.env.MOCK_RELEASE === 'none' ? null : MOCK_RELEASE;
  if (o.state === 'checking' && now > o.until) {
    o.checkedAt = now;
    if (!hasInternet()) Object.assign(o, { state: 'failed', message: 'Cannot reach GitHub. Does the network have internet?' });
    else if (!release) Object.assign(o, { state: 'noRelease', message: 'No release has been published yet.' });
    else o.state = compareVersions(release.version, state.update.version) > 0 ? 'available' : 'upToDate';
  }
  if (o.state === 'downloading') {
    o.received = Math.min(MOCK_RELEASE.size, Math.round((now - o.started) / 6000 * MOCK_RELEASE.size));
    if (o.received >= MOCK_RELEASE.size && now - o.started > 7000) {
      o.state = 'installed';
      const from = state.update.version;
      state.update = { ...state.update, from, version: MOCK_RELEASE.version, pendingUntil: now + 3000 + 9000, last: null };
      state.downUntil = now + 3000 + 5000;
      setTimeout(() => { state.online = { state: 'upToDate', checkedAt: Date.now(), until: 0, received: 0, message: '', manual: false }; }, 3000);
    }
  }
  const out = { repo: 'Hyla15/canchecked-screen', internet: hasInternet(), state: o.state, manual: o.manual };
  if (o.checkedAt) out.checkedAgoS = Math.round((now - o.checkedAt) / 1000);
  if (o.message) out.message = o.message;
  if (release && (o.state === 'available' || o.state === 'upToDate' || o.state === 'downloading' || o.state === 'installed')) {
    out.latest = { ...release, newer: compareVersions(release.version, state.update.version) > 0 };
  }
  if (o.state === 'downloading' || o.state === 'installed') Object.assign(out, { received: o.received, total: MOCK_RELEASE.size });
  return out;
}

function updateState() {
  const u = state.update;
  if (u.pendingUntil && Date.now() > u.pendingUntil) {
    u.pendingUntil = 0;
    u.last = { result: 'installed', version: u.version, from: u.from };
  }
  return {
    version: u.version, built: u.built, app: 'canchecked-screen', hw: 'esp32s3-16mb', chipId: 9,
    running: u.from ? 'app1' : 'app0', next: u.from ? 'app0' : 'app1', maxBytes: 3 * 1024 * 1024,
    pendingVerify: !!u.pendingUntil, uploading: false, received: 0, total: 0, ...(u.last ? { last: u.last } : {}),
    online: onlineState(),
  };
}

// ---- HTTP -----------------------------------------------------------------------------

function send(res, status, obj) {
  res.writeHead(status, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' });
  res.end(JSON.stringify(obj));
}
const fail = (res, status, error) => send(res, status, { ok: false, error });

async function body(req, limit = 4 * 1024 * 1024) {
  const chunks = [];
  let n = 0;
  for await (const c of req) {
    n += c.length;
    if (n > limit) throw new Error('too large');
    chunks.push(c);
  }
  return Buffer.concat(chunks);
}

async function json(req) {
  return JSON.parse((await body(req)).toString('utf8') || '{}');
}

const routes = {
  'GET /api/catalog': () => ({
    gen: state.gen, pg: state.pg,
    profile: { id: 'me442', name: 'ME442', fromSeed: false, problem: '', bitrate: 500000, autoBitrate: true, warnings: [] },
    values: catalog(),
    channels: CHANNELS.map((c) => ({ ...c, mapped: mapped.has(c.id) })),
  }),
  'GET /api/screen': () => ({ gen: state.gen, config: state.screen, warnings: [] }),
  'PUT /api/screen': async (req) => {
    const cfg = await json(req);
    if (!Array.isArray(cfg.pages) || !cfg.pages.length) return [400, { ok: false, error: 'display.json needs at least one page' }];
    const before = JSON.stringify(state.screen.values.map((v) => v.key).filter((k) => k.includes(':')).sort());
    state.screen = { ...state.screen, ...cfg, schema: 1 };
    state.screen.activePage = Math.min(state.screen.activePage || 0, state.screen.pages.length - 1);
    const after = JSON.stringify(state.screen.values.map((v) => v.key).filter((k) => k.includes(':')).sort());
    if (before !== after) state.pg++;
    state.gen++;
    return { ok: true, gen: state.gen, warnings: [] };
  },
  'POST /api/preview': async (req, url) => {
    const cfg = await json(req);
    const index = Number(url.searchParams.get('page') ?? cfg.activePage ?? 0);
    if (!cfg.pages || !cfg.pages[index]) return [400, { ok: false, error: 'No such page.' }];
    return preview(cfg, index);
  },
  'GET /api/layouts': () => ({
    screen: screenInfo(),
    layouts: LAYOUTS.map((l) => ({
      id: l.id, name: l.name, description: l.description, fits: true, round: true, rect: true,
      slots: l.slots.map(([name, kind, preferred]) => ({ name, kind, preferred })),
      settings: l.settings, preview: l.rects.map(rect),
    })),
  }),
  'GET /api/signals': () => JSON.parse(signalsText),
  'GET /api/frames': () => mockFrames(),
  'POST /api/frames/reset': () => { framesResetAt = Date.now(); frameState.clear(); return { ok: true }; },
  'POST /api/page': async (req) => {
    const { index } = await json(req);
    if (!(index >= 0 && index < state.screen.pages.length)) return [400, { ok: false, error: 'That page does not exist (or the screen is busy).' }];
    state.screen.activePage = index;
    state.gen++;
    return { ok: true, page: index };
  },
  'POST /api/nav': async (req) => {
    nav((await json(req)).action);
    return { ok: true };
  },
  'GET /api/device': () => state.device,
  'PUT /api/device': async (req) => {
    const b = await json(req);
    if (b.brightness !== undefined) state.device.brightness = b.brightness;
    if (b.rotation !== undefined) state.device.rotation = b.rotation;
    return { ok: true, ...state.device };
  },
  'GET /api/info': () => ({
    firmware: { version: state.update.version, built: state.update.built, idf: 'v5.5.6', arduino: '3.3.13' },
    device: { chip: 'ESP32-S3', uptimeS: Math.floor((Date.now() - state.started) / 1000), heapFree: 214000, heapMin: 188000, psramFree: 8100000, fsUsed: 61440, fsTotal: 10354688 },
    demo: state.demo, wifi: wifiStatus(),
  }),
  'GET /api/wifi': () => ({
    settings: {
      ap: { ssid: state.wifi.ap.ssid, mode: state.wifi.ap.mode, minutes: state.wifi.ap.minutes, defaultPassword: state.wifi.ap.password === 'mx5dashboard' },
      sta: { enabled: state.wifi.sta.enabled, ssid: state.wifi.sta.ssid, hasPassword: !!state.wifi.sta.password },
      hostname: state.wifi.hostname,
    },
    status: wifiStatus(),
  }),
  'PUT /api/wifi': async (req) => {
    const p = await json(req);
    const w = structuredClone(state.wifi);
    if (p.ap) {
      if (p.ap.password !== undefined && (p.ap.password.length < 8 || p.ap.password.length > 63)) return [400, { ok: false, error: "The dashboard's Wi-Fi password must be 8 to 63 characters." }];
      Object.assign(w.ap, p.ap);
    }
    if (p.sta) {
      if (p.sta.ssid !== undefined && p.sta.ssid !== w.sta.ssid && p.sta.password === undefined) w.sta.password = '';
      Object.assign(w.sta, p.sta);
    }
    if (p.hostname !== undefined) {
      if (!/^[a-z0-9-]{1,32}$/.test(p.hostname)) return [400, { ok: false, error: 'The name may only use a to z, 0 to 9 and -.' }];
      w.hostname = p.hostname;
    }
    state.wifi = w;
    return { ok: true };
  },
  'POST /api/wifi/scan': () => {
    state.scan = { running: true, at: Date.now(), networks: [] };
    setTimeout(() => {
      state.scan = { running: false, at: Date.now(), networks: [
        { ssid: 'Home', rssi: -52, open: false }, { ssid: "Phone's hotspot", rssi: -63, open: false }, { ssid: 'Neighbours', rssi: -80, open: false }, { ssid: 'Cafe', rssi: -84, open: true },
      ] };
    }, 2500);
    return { ok: true };
  },
  'GET /api/wifi/scan': () => ({ running: state.scan.running, ageS: Math.floor((Date.now() - state.scan.at) / 1000), networks: state.scan.networks }),
  'GET /api/update': () => updateState(),
  'DELETE /api/update/last': () => { state.update.last = null; return { ok: true }; },
  'POST /api/update/check': () => {
    if (!hasInternet()) return [409, { ok: false, error: 'The dashboard has no internet. Connect it to a home network or a phone hotspot on the Network tab.' }];
    Object.assign(state.online, { state: 'checking', until: Date.now() + 1500, message: '', manual: true });
    return { ok: true };
  },
  'POST /api/update/install': async (req) => {
    const { version } = await json(req);
    onlineState();
    if (state.online.state !== 'available' || version !== MOCK_RELEASE.version) return [409, { ok: false, error: `Version ${version} is not the one the last check found. Check again.` }];
    Object.assign(state.online, { state: 'downloading', started: Date.now(), received: 0 });
    return { ok: true };
  },
  'POST /api/update': async (req) => {
    const bytes = new Uint8Array(await body(req, 4 * 1024 * 1024));
    const check = checkFirmware(bytes, { chipId: 9, app: 'canchecked-screen', hw: 'esp32s3-16mb' });
    if (!check.ok) return [400, { ok: false, error: check.error }];
    const from = state.update.version;
    state.update = { ...state.update, from, version: check.id.version, pendingUntil: Date.now() + 9000, last: null };
    state.downUntil = Date.now() + 2000 + 5000;
    return { ok: true, version: check.id.version, from, restartInMs: 2000 };
  },
  'POST /api/demo': async (req) => { state.demo = !!(await json(req)).on; return { ok: true }; },
  'POST /api/restart': () => { state.downUntil = Date.now() + 1000 + 4000; return { ok: true }; },
};

function nav(a) {
  const n = state.screen.pages.length;
  if (a === 'left') state.screen.activePage = (state.screen.activePage + n - 1) % n;
  else if (a === 'right') state.screen.activePage = (state.screen.activePage + 1) % n;
  else if (a === 'up') state.device.brightness = Math.min(255, state.device.brightness + 32);
  else if (a === 'down') state.device.brightness = Math.max(8, state.device.brightness - 32);
  if (a === 'left' || a === 'right') state.gen++;
}

const server = createServer(async (req, res) => {
  const url = new URL(req.url, 'http://localhost');
  if (Date.now() < state.downUntil) {
    req.socket.destroy();  // "restarting"
    return;
  }
  const handler = routes[`${req.method} ${url.pathname}`];
  if (handler) {
    try {
      const out = await handler(req, url);
      if (Array.isArray(out)) send(res, out[0], out[1]);
      else send(res, 200, out);
    } catch (e) {
      fail(res, 400, `Bad request: ${e.message}`);
    }
    return;
  }
  if (url.pathname.startsWith('/api/')) return fail(res, 404, 'Not found.');
  const path = normalize(join(WEB, url.pathname === '/' ? 'index.html' : decodeURIComponent(url.pathname)));
  if (!path.startsWith(WEB + sep)) return fail(res, 404, 'Not found.');
  try {
    const data = await readFile(path);
    res.writeHead(200, { 'Content-Type': TYPES[extname(path)] || 'application/octet-stream', 'Cache-Control': 'no-cache' });
    res.end(data);
  } catch (e) {
    fail(res, 404, 'Not found.');
  }
});

// ---- WebSocket (just enough: text frames, no fragmentation) ---------------------------

const sockets = new Set();

server.on('upgrade', (req, socket) => {
  if (Date.now() < state.downUntil || new URL(req.url, 'http://localhost').pathname !== '/ws') {
    socket.destroy();
    return;
  }
  const accept = createHash('sha1').update(`${req.headers['sec-websocket-key']}258EAFA5-E914-47DA-95CA-C5AB0DC85B11`).digest('base64');
  socket.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`);
  sockets.add(socket);
  let buf = Buffer.alloc(0);
  socket.on('data', (chunk) => {
    buf = Buffer.concat([buf, chunk]);
    while (buf.length >= 2) {
      const op = buf[0] & 0x0f;
      let len = buf[1] & 0x7f;
      let off = 2;
      if (len === 126) { len = buf.readUInt16BE(2); off = 4; } else if (len === 127) { socket.destroy(); return; }
      const masked = buf[1] & 0x80;
      if (buf.length < off + (masked ? 4 : 0) + len) return;
      const mask = masked ? buf.subarray(off, off + 4) : null;
      off += masked ? 4 : 0;
      const payload = Buffer.from(buf.subarray(off, off + len));
      if (mask) for (let i = 0; i < payload.length; i++) payload[i] ^= mask[i % 4];
      buf = buf.subarray(off + len);
      if (op === 8) { socket.end(); return; }
      if (op === 1) {
        try {
          const msg = JSON.parse(payload.toString('utf8'));
          if (msg.t === 'nav') nav(msg.a);
        } catch (e) { /* ignore */ }
      }
    }
  });
  const drop = () => sockets.delete(socket);
  socket.on('close', drop);
  socket.on('error', drop);
});

function frame(text) {
  const data = Buffer.from(text, 'utf8');
  const head = data.length < 126 ? Buffer.from([0x81, data.length]) : Buffer.from([0x81, 126, data.length >> 8, data.length & 0xff]);
  return Buffer.concat([head, data]);
}

setInterval(() => {
  if (Date.now() < state.downUntil) {
    for (const s of sockets) s.destroy();
    sockets.clear();
    return;
  }
  const f = frame(live());
  for (const s of sockets) s.write(f);
}, 100);

server.listen(PORT, () => console.log(`Mock dashboard on http://localhost:${PORT}/`));
