// Stand-in for the dashboard, to work on the web interface without the hardware:
//
//   node tools/mock_server.mjs [port] [--ecu=me442|emu|haltech] [--skip=1543,...] [--silent] [--safe[=novalues]]
//        [--no-profile] [--bad-contact] [--storage=error|new] [--free=<KB>] [--elsewhere] [--replay=drive.mxlog [--speed=4]]
//
// (default port 8466; 0: any free one) then open http://localhost:8466/. Serves web/ and answers
// the same API with made-up but consistent data: moving values over the WebSocket, pages, layouts with
// approximate positions, profiles (in memory: uploads are lost when it stops), Wi-Fi
// settings and a firmware update that "restarts" for a few seconds. The "car" on the bus
// sends the messages of an ECU's DBC (--ecu; --skip leaves messages out), whatever profile
// is active, so a profile that does not fit shows it. --silent accepts the WebSocket but
// never sends on it, as a dashboard whose live messages do not arrive. --safe starts in safe
// mode (after crashes in a row, with the report of the last one), until a save or a restart;
// --safe=novalues after more of them, without a profile. --no-profile: it is not known which profile
// was in use, until one is chosen. --bad-contact: many bus errors between the good frames, so the
// dashboard only listens. --storage=error: the storage cannot be opened, so nothing is saved until it
// is erased; --storage=new: it was empty and has been prepared; --free=<KB>: so much room is left at the start. --replay plays a log that was downloaded
// from a dashboard instead of the made-up drive, over and over, --speed times as fast: what is not in the log is "--",
// and the demo values are off. --elsewhere answers as to a device on another network than the
// dashboard's own Wi-Fi: the page is closed there until it is opened with a password. While it runs, POST /__elsewhere {"on": true|false} moves the device, and
// POST /__restarted makes it forget what a restart does; POST /__motion says how the motion sensor is (all mock
// only). No dependencies.

import { createHash, randomBytes } from 'node:crypto';
import { readdir, readFile } from 'node:fs/promises';
import { createServer } from 'node:http';
import { extname, join, normalize, sep } from 'node:path';
import { frameKey } from '../web/js/dbc/can_id.js';
import { decodeDbcBytes, parseDbc, toSignalsLayer } from '../web/js/dbc/parser.js';
import { CUSTOM_ID, MAX_OF, normalizeCustom } from '../web/js/model/custom_layout.js';
import { normalizeStyle } from '../web/js/model/gauge.js';
import { GAUGE_DEFAULTS } from '../web/js/model/gauge_defaults.js';
import { storedColdEngine } from '../web/js/model/cold_engine.js';
import { normalizePageRules, pageRulesOf, ruleMargin, ruleScale, setPageRules } from '../web/js/model/page_rules.js';
import { PageSwitcher } from './page_switcher.mjs';
import { MOTION, differenceOf, differencesOf, ownEntry, usedKeys } from '../web/js/model/own_values.js';
import { FILTERS, MAX_TURN } from '../web/js/model/motion.js';
import { checkFirmware, compareVersions } from '../web/js/model/firmware.js';
import { HOT, valueDisplay } from '../web/js/model/screen.js';
import { storedShiftLight } from '../web/js/model/shift_light.js';
import { decodeAnimation, firstFrameFile } from '../web/js/model/boot_anim.js';
import { BACKGROUND_FILES } from '../web/js/model/background.js';
import { ANIMAL_IDS as CRITTERS } from '../web/js/model/critter_frames.js';
import { ANIMALS, normalizeStartup } from '../web/js/model/startup.js';
import { MAX_UPLOAD_BYTES, screenOf } from '../web/js/model/startup_upload.js';
import { autoMap, decodeFromFrame } from '../web/js/profile/automap.js';
import { CAN_BITRATES } from '../web/js/profile/build.js';
import { CHANNELS } from '../web/js/profile/channels.js';
import { effectiveSignal, normalizeMapping } from '../web/js/profile/mapping.js';
import { bytesToHex, encodeSignal } from './can_encode.mjs';
import { root } from './cli.mjs';
import { Access, newDevices, pageAccess } from './mock_access.mjs';
import { LogPlayer, openLog, speedOf } from './log_player.mjs';
import { MockLogs } from './mock_logs.mjs';
import { MockMaps } from './mock_maps.mjs';

const WEB = join(root, 'web');

// A fingerprint of the page, like the firmware's (tools/embed_assets.py): restart the mock
// after changing web/ and an open page offers to reload.
async function webBuild() {
  const hash = createHash('sha256');
  const walk = async (dir) => {
    const entries = (await readdir(dir, { withFileTypes: true })).filter((e) => !e.name.startsWith('.'));
    entries.sort((a, b) => (a.name < b.name ? -1 : 1));
    for (const e of entries) {
      const full = join(dir, e.name);
      if (e.isDirectory()) await walk(full);
      else hash.update(`${full.slice(WEB.length)}\n`).update(await readFile(full));
    }
  };
  await walk(WEB);
  return hash.digest('hex').slice(0, 12);
}
const WEB_BUILD = await webBuild();
const args = process.argv.slice(2);
const PORT = Number(args.find((a) => /^\d+$/.test(a)) ?? 8466);
let safeMode = { '--safe': 'standard', '--safe=novalues': 'novalues' }[args.find((a) => a.startsWith('--safe'))] || '';  // as app::safeStage(): a save or a restart leaves it
const option = (name, dflt) => (args.find((a) => a.startsWith(`--${name}=`)) || `=${dflt}`).split('=')[1];
let storage = option('storage', 'ok');  // as dash::storageStartName()
const replay = option('replay', '') ? new LogPlayer(openLog(option('replay', '')), { speed: speedOf(option('speed', '1')), begin: Date.now() }) : null;
const NOT_OPEN = 'The storage with your settings, profiles and pictures cannot be opened.';
const TYPES = { '.html': 'text/html; charset=utf-8', '.css': 'text/css; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.mjs': 'text/javascript; charset=utf-8', '.json': 'application/json', '.svg': 'image/svg+xml' };
let FS_TOTAL = 10354688;
const MAX_FILE = 4 * 1024 * 1024;
const MAX_WHOLE = 512 * 1024;  // profile.json and mapping.json, which the dashboard reads in one piece

// ---- profiles (in memory) ------------------------------------------------------------------

const store = new Map();   // id -> Map(file name -> Buffer)
const staged = new Map();  // "id/name" -> Buffer
const index = { active: 'me442', order: [] };
const NO_PROFILE = { id: '', profile: {}, signals: { messages: [] }, mapping: normalizeMapping({}) };  // as app::Runtime::hasProfile()
const PROFILE_FILES = ['profile.json', 'signals.json', 'mapping.json', 'source.dbc'];

// The seed profiles of the firmware (profiles/seeds.json), as a new dashboard has them.
const SEED_IDS = JSON.parse(await readFile(join(root, 'profiles/seeds.json'), 'utf8')).profiles;
const seedFiles = new Map();  // id -> Map(file name -> Buffer), the firmware's built-in copies

async function seed() {
  for (const id of SEED_IDS) {
    const files = new Map();
    for (const f of PROFILE_FILES) files.set(f, await readFile(join(root, 'profiles', id, f)));
    seedFiles.set(id, files);
    store.set(id, new Map(files));
    index.order.push(id);
  }
  index.active = args.includes('--no-profile') || storage === 'error' ? '' : SEED_IDS[0];
}
await seed();

const jsonOf = (buf) => JSON.parse(buf.toString('utf8'));
let activeCache = null;

// The active profile, parsed.
function active() {
  if (safeMode === 'novalues' || !index.active) return NO_PROFILE;
  if (activeCache && activeCache.id === index.active) return activeCache;
  const files = store.get(index.active);
  const profile = jsonOf(files.get('profile.json'));
  activeCache = {
    id: index.active, profile, signals: jsonOf(files.get('signals.json')),
    mapping: normalizeMapping(jsonOf(files.get('mapping.json'))),
  };
  return activeCache;
}

function profileChanged() {
  safeMode = '';  // a saved profile change: the stored files are used again
  activeCache = null;
  state.pg++;
  state.gen++;
}

const fsUsed = () => 61440 + [...store.values()].reduce((n, files) => n + [...files.values()].reduce((m, b) => m + b.length + 4096, 0), 0)
  + [...state.backgrounds.values()].reduce((n, d) => n + d.length, 0) + (state.startupCustom?.length ?? 0);

function profileProblem() {
  if (safeMode === 'novalues') return 'Safe mode: the profile is not read, because the dashboard kept crashing.';
  if (storage === 'error') return NOT_OPEN;
  return index.active ? '' : 'It is not known which profile was in use.';
}

function loadedInfo() {
  const p = active();
  return { id: p.id, fromSeed: false, problem: profileProblem(), warnings: profileWarnings(p) };
}

const crashes = () => ({ standard: 3, novalues: 6 })[safeMode] || 0;

// Mapped channels whose signal is missing, as the firmware reports them.
function profileWarnings(p) {
  const out = [];
  for (const [ch, m] of Object.entries(p.mapping.channels)) {
    if (m && !effectiveSignal(p.signals, p.mapping, m)) out.push(`${ch}: signal ${m.signal} not found in message ${m.msg}`);
  }
  return out;
}

// ---- the "car" on the bus -------------------------------------------------------------

const ECUS = {
  me442: 'test/fixtures/ME1_4.dbc',
  emu: 'test/fixtures/ECUMaster_EMU_Black_CAN_stream.dbc',
  haltech: 'test/fixtures/Haltech_Broadcast_V2.dbc',
};
const ECU = ECUS[option('ecu', 'me442')] ? option('ecu', 'me442') : 'me442';
const SKIP = new Set(option('skip', '').split(',').filter(Boolean).map(Number));
const SILENT = args.includes('--silent');
const BAD_CONTACT = args.includes('--bad-contact');
let elsewhere = args.includes('--elsewhere');  // not web::onOwnWifi()
// As dash::crashReportText writes it.
const MOCK_CRASH = {
  version: '0.4.0-dev',
  text: `MX5 Dash crash report
Firmware that crashed:  0.4.0-dev
Firmware that runs now: 0.4.0-dev
Restarted by: a crash
Crashes in a row: 3
Task: display
Reason: read from an address that does not exist (LoadProhibited)
Places in the program, the last one first:
  0x4203a1c4
  0x4203b022
  0x4037f655
`,
};
const car = toSignalsLayer(parseDbc(decodeDbcBytes(await readFile(join(root, ECUS[ECU])))));
const carMap = autoMap(car).channels;  // which signal of the car carries which channel
const carChannelOf = new Map(Object.entries(carMap).map(([ch, m]) => [`${m.msg}:${m.signal}`, ch]));

const MOCK_FILES = new Set(Object.values(ECUS).map((p) => p.split('/').pop()));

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
  gen: 1, pg: 1, demo: !replay, rx: 0, started: Date.now(), bootAt: Date.now(), downUntil: 0,
  crash: safeMode ? MOCK_CRASH : null,
  // The dashboard's clock: unknown until a phone sets it (no RTC battery in the mock).
  clock: { offsetMs: null, source: 'none', setAt: 0, tz: '', zone: '' },
  device: { brightness: 200, rotation: 0, touch: true, hot: { dim: false, limitC: 80, dimmed: false }, width: 466, height: 466, round: true, panel: 'co5300', motion: { sensor: true, levelled: true, filter: 'calm', turn: 0 } },
  levelProblem: '',  // why the motion sensor cannot be levelled now (POST /__motion)
  startupCustom: null,  // your own startup animation, once uploaded
  backgrounds: new Map(),  // page background files: id -> bytes
  screen: {
    schema: 1,
    values: CHANNELS.filter((c) => c.id !== 'protection_flags').map((c) => ({ key: c.id })),
    pages: [{ layout: 'big1small4', assign: 'auto', settings: {} }, { layout: 'grid6', assign: 'auto', settings: {} }],
    activePage: 0, pixelShift: true, refresh: 5,
    theme: { background: '#000000', value: '#FFFFFF', label: '#808080', unit: '#BDBDBD', bar: '#9C9C9C', needle: '#FF4A1C' },
    shiftLight: { enabled: false, rpm: 6500 },
    startup: { animation: 'raccoon', seconds: 3 },
  },
  wifi: {
    ap: { ssid: 'MX5-Dash', password: 'mockpassword', mode: 'timeout', minutes: 10 },
    sta: { enabled: false, networks: [], joined: '' }, hostname: 'mx5dash',
    page: { open: false, salt: '', hash: '', rounds: 0, devices: '' },  // as dash::PageAccess
  },
  apNeededAt: 0,  // when the phone was on the dashboard's own Wi-Fi for the last time
  liveKey: randomBytes(16).toString('hex'),
  scan: { running: false, at: 0, networks: [] },
  update: { version: '0.4.0-dev', built: '2026-12-10 21:04', pendingUntil: 0, last: null, from: null, running: 'app0' },
  // Online update: a release "on GitHub", reachable once the mock has internet (Network tab:
  // home network "Home"). Set MOCK_RELEASE=none to see "no release yet", MOCK_RELEASE=nohash for one
  // without a SHA-256.
  online: { state: 'idle', checkedAt: 0, until: 0, received: 0, message: '', manual: false },
};

const access = new Access(() => state.wifi.page);

function catalog() {
  const p = active();
  const values = [];
  for (const c of CHANNELS) {
    const m = p.mapping.channels[c.id];
    if (!m) continue;
    const e = effectiveSignal(p.signals, p.mapping, m);
    const [gaugeMin, gaugeMax] = GAUGE_DEFAULTS[c.id] || [c.min, c.max];
    values.push({
      key: c.id, label: c.label, unit: c.unit, decimals: c.decimals, available: !!e, channel: true,
      min: c.min, max: c.max, gaugeMin, gaugeMax, msg: m.msg, ext: !!m.ext, signal: m.signal,
    });
  }
  const differences = differencesOf(state.screen);
  for (const key of usedKeys(state.screen)) {
    const k = /^(x?)(\d+):(.+)$/.exec(key);
    if (!k || values.some((x) => x.key === key)) continue;
    const ref = { msg: Number(k[2]), ext: k[1] === 'x', signal: k[3] };
    const e = effectiveSignal(p.signals, p.mapping, ref);
    values.push({
      key, label: ref.signal, unit: e ? e.sig.unit || '' : '', decimals: e && Math.abs(e.sig.factor) < 1 ? 1 : 0,
      available: !!e, channel: false, gaugeMin: 0, gaugeMax: 100, msg: ref.msg, ext: ref.ext, signal: ref.signal,
    });
  }
  // The values that do not come from the bus are last, as on the dashboard.
  const own = [...MOTION.map((m) => m.key), ...differences.map((d) => `diff${d.id}`)];
  return [...values, ...own.map((key) => ownEntry(key, state.screen, { values }))];
}

// A value that is off is never shown, also on a page that names it (as dashcore's namedValue()).
const isOff = (cfg, key) => cfg.values.some((v) => v.key === key && v.enabled === false);

function assign(layout, page) {
  const cat = catalog();
  const keys = new Array(layout.slots.length).fill('');
  if (Array.isArray(page.assign)) {
    page.assign.slice(0, keys.length).forEach((k, i) => { keys[i] = cat.some((c) => c.key === k) && !isOff(state.screen, k) ? k : ''; });
    return keys;
  }
  const candidates = state.screen.values.filter((v) => v.enabled !== false && v.auto !== false && cat.some((c) => c.key === v.key)).map((v) => v.key);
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

// A custom page as the firmware previews it: values, status and clock, clipped to the screen.
function customPreview(cfg, page) {
  const sc = screenInfo();
  const c = normalizeCustom(page.custom, sc);
  const cat = catalog();
  const clip = (it) => {
    const x0 = Math.max(2, it.x), y0 = Math.max(2, it.y);
    const x1 = Math.min(sc.w - 2, it.x + it.w), y1 = Math.min(sc.h - 2, it.y + it.h);
    return x1 > x0 && y1 > y0 ? { x: x0, y: y0, w: x1 - x0, h: y1 - y0 } : null;
  };
  const out = { screen: sc, fallback: false, layout: CUSTOM_ID, slots: [] };
  c.items.forEach((it, i) => {
    if (it.type in MAX_OF) return;
    const r = clip(it);
    if (it.type === 'status' || it.type === 'clock') {
      if (r) out[it.type] = r;
      return;
    }
    const entry = isOff(cfg, it.key) ? null : cat.find((e) => e.key === it.key);
    const ov = (entry && cfg.values.find((v) => v.key === it.key)) || {};
    const o = { name: `item${i + 1}`, item: i, kind: it.big ? 'big' : 'value', style: normalizeStyle(it.style), key: it.key };
    if (r) o.rect = r;
    o.label = ov.label || (entry ? entry.label : it.key);
    o.unit = valueDisplay(it.key, cfg, { values: entry ? cat : [] }).unit;
    o.available = !!(entry && entry.available);
    out.slots.push(o);
  });
  return out;
}

function preview(cfg, index) {
  const page = cfg.pages[index];
  if (page.layout === CUSTOM_ID) return customPreview(cfg, page);
  const layout = LAYOUTS.find((l) => l.id === page.layout) || LAYOUTS[0];
  const saved = state.screen;
  state.screen = cfg;  // assign() reads the value list of the config being previewed
  const keys = assign(layout, page);
  state.screen = saved;
  const cat = catalog();
  return {
    screen: screenInfo(), fallback: layout.id !== page.layout, layout: layout.id,
    slots: layout.slots.map(([name, kind], i) => {
      const o = { name, kind, style: normalizeStyle((page.styles || [])[i]) };
      if (keys[i]) {
        const entry = cat.find((c) => c.key === keys[i]);
        const ov = cfg.values.find((v) => v.key === keys[i]) || {};
        o.rect = rect(layout.rects[i]);
        o.key = keys[i];
        o.label = ov.label || entry.label;
        o.unit = valueDisplay(keys[i], cfg, { values: cat }).unit;
        o.available = true;
      }
      return o;
    }),
    status: { x: 108, y: 394, w: 250, h: 30 },
  };
}

function fakeValues(t) {
  if (replay && !state.demo) return replay.values();
  const s = t / 1000;
  return {
    rpm: 900 + 3000 * (1 + Math.sin(s / 2)), tps: 50 + 45 * Math.sin(s / 2), map: 30 + 60 * (1 + Math.sin(s / 2)) / 2,
    clt: 88 + 2 * Math.sin(s / 20), iat: 31 + Math.sin(s / 15), afr: 14.7 + 1.5 * Math.sin(s * 1.3), lambda: 1 + 0.1 * Math.sin(s * 1.3),
    afr_target: 14.7, lambda_target: 1, batt: 13.8 + 0.2 * Math.sin(s), ign_adv: 18 + 6 * Math.sin(s / 2), oil_press: 300 + 150 * Math.sin(s / 2),
    oil_temp: 95 + 3 * Math.sin(s / 30), fuel_press: 300, egt1: 650 + 100 * Math.sin(s / 3), gear: 3, speed: 80 + 20 * Math.sin(s / 5),
    protection_flags: Math.floor(s / 4) % 3 === 2 ? 2 : 0,  // oil pressure now and then
  };
}

// The motion sensor: bends to both sides while the car speeds up and brakes. Nothing before it is
// levelled, but the demo has them.
function motionValues(t) {
  const { sensor, levelled } = state.device.motion;
  if (!state.demo && !(sensor && levelled)) return {};
  if (replay && !state.demo) {
    const logged = replay.values();
    return Object.fromEntries(MOTION.map(({ key }) => [key, logged[key] ?? null]));
  }
  const s = t / 1000;
  const lat = 0.9 * Math.sin(s * 2 * Math.PI / 7);
  const long = 0.6 * Math.sin(s * 2 * Math.PI / 5);
  return { g_lat: lat, g_long: long, g_total: Math.hypot(lat, long) };
}

// What the dashboard shows: demo values or the bus decoded with the active profile, the motion
// sensor, and the differences.
function liveValues(t) {
  const cat = catalog();
  const values = { ...(state.demo ? demoValues(t, cat) : busValues(t, cat)), ...motionValues(t) };
  for (const { key } of cat) {
    const d = differenceOf(key, state.screen);
    if (!d) continue;
    const [a, b] = [values[d.a] ?? null, values[d.b] ?? null];
    values[key] = a === null || b === null || !ownEntry(key, state.screen, { values: cat }).available ? null : a - b;
  }
  const round = (v, c) => (v === null || v === undefined ? null : Number(v.toFixed(Math.min(4, c.decimals + 1))));
  return cat.map((c) => round(values[c.key], c));
}

function demoValues(t, cat) {
  const fake = fakeValues(t);
  return Object.fromEntries(cat.map((c) => [c.key, fake[c.key] ?? (Math.sin(t / 1000) * 100)]));
}

function busValues(t, cat) {
  // As they were, not as this car's messages can carry them; what the log does not have is not there.
  if (replay && !state.demo) {
    const logged = replay.values();
    return Object.fromEntries(cat.filter((c) => c.signal).map((c) => [c.key, logged[c.key] ?? null]));
  }
  const p = active();
  const bus = new Map(carFrames(t).map(({ m, bytes }) => [frameKey(m.id, m.ext), { bytes, dlc: bytes.length }]));
  return Object.fromEntries(cat.filter((c) => c.signal).map((c) => {
    const ref = c.channel ? p.mapping.channels[c.key] : { msg: c.msg, ext: c.ext, signal: c.signal };
    const e = ref && effectiveSignal(p.signals, p.mapping, ref);
    const frame = e && bus.get(frameKey(e.msg, e.ext));
    if (!frame) return [c.key, null];
    const v = decodeFromFrame(e.message || { signals: [e.sig] }, e.sig, frame);
    return [c.key, v !== null && c.channel && ref.convert ? v * ref.convert.scale + ref.convert.offset : v];
  }));
}

// ---- the bus: the car's messages with the demo values ----------------------------------

const frameState = new Map(); // id -> { firstMs }
let framesResetAt = Date.now();

// One frame per message of the car's DBC, with the demo values in the car's units.
function carFrames(now) {
  const fake = fakeValues(now);
  const s = now / 1000;
  const out = [];
  for (const m of car.messages) {
    if (SKIP.has(m.id)) continue;
    const bytes = new Uint8Array(m.dlc);
    for (const sig of m.signals) {
      if (sig.mux && sig.mux.switch !== undefined && sig.mux.value !== 0) continue;  // page 0 only
      const ch = carChannelOf.get(`${m.id}:${sig.name}`);
      let v = ch !== undefined ? fake[ch] : null;
      if (v !== null && v !== undefined && carMap[ch].convert) v = (v - carMap[ch].convert.offset) / carMap[ch].convert.scale;
      if (sig.mux && sig.mux.role === 'multiplexor') v = 0;
      if (v === null || v === undefined) v = (sig.min ?? 0) + Math.abs(Math.sin(s / 7 + sig.start)) * 10;
      encodeSignal(bytes, sig, v);
    }
    out.push({ m, bytes });
  }
  return out;
}

function mockFrames() {
  const now = Date.now();
  const frames = carFrames(now).map(({ m, bytes }) => {
    const hz = m.id === 0x340 ? 10 : 50;
    const key = frameKey(m.id, m.ext);
    const st = frameState.get(key) || { firstMs: Math.max(framesResetAt, state.started) };
    frameState.set(key, st);
    return {
      id: m.id, ext: !!m.ext, dlc: m.dlc, data: bytesToHex(bytes),
      hz, n: Math.floor((now - st.firstMs) / 1000 * hz), age: Math.floor(Math.random() * 1000 / hz),
    };
  });
  const s = now / 1000;
  frames.push({ id: 0x7E8, ext: false, dlc: 3, data: '0241' + (Math.floor(s) % 256).toString(16).toUpperCase().padStart(2, '0'), hz: 1, n: Math.floor((now - framesResetAt) / 1000), age: 400 });
  frames.sort((a, b) => (a.ext - b.ext) || (a.id - b.id));
  return { now: now - state.started, ids: frames.length, untracked: 0, rx: frames.reduce((t, f) => t + f.n, 0), frames };
}

// The bus in the live message; with a bad contact as in state "errors" (dash::BusGuard), waiting 5 minutes.
function canStatus(now) {
  const win = Math.min(60, Math.floor((now - state.started) / 1000));
  const can = { state: 'running', kbps: 500, lo: false, rx: state.rx, data: false, err: 0, fpm: 0, win };
  if (storage === 'error') return { ...can, state: 'listen-only', lo: true };
  if (!BAD_CONTACT) return can;
  const wait = 300 - Math.floor((now - state.started) / 1000) % 300;
  return { ...can, state: 'errors', lo: true, wait, data: true, err: win * 21, fpm: win * 380 };
}

function live() {
  const now = Date.now();
  const v = liveValues(now);
  const { page, rule } = shownPage(now, v);
  return JSON.stringify({
    t: 'live', gen: state.gen, pg: state.pg, page, ...(rule ? { rule } : {}), pages: state.screen.pages.length,
    up: Math.floor((now - state.bootAt) / 1000),
    can: canStatus(now),
    demo: state.demo, v, ...(safeMode ? { safe: true } : {}),
    ...(state.online.state === 'available' ? { upd: MOCK_RELEASE.version } : {}),
  });
}

// The networks the mock can join, strongest first.
const IN_RANGE = { Home: { ip: '192.168.1.57', rssi: -61 }, "Phone's hotspot": { ip: '192.168.43.7', rssi: -63 } };

// As dash::ApTimer: how long the dashboard's own Wi-Fi stays on, 0: it is off. Always: Infinity.
function apLeftMs() {
  const now = Date.now();
  if (!elsewhere) state.apNeededAt = now;
  const { mode, minutes } = state.wifi.ap;
  if (mode !== 'timeout') return Infinity;
  return Math.max(0, state.bootAt + minutes * 60000 - now, state.apNeededAt + 10 * 60000 - now);
}

function wifiStatus() {
  const w = state.wifi;
  const left = apLeftMs();
  const known = (ssid) => w.sta.networks.some((n) => n.ssid === ssid);
  const sta = { enabled: w.sta.enabled, state: 'off', ssid: '', ip: '', rssi: 0, problem: '', retryInS: 0, waitsForPhones: false };
  if (w.sta.enabled) {
    // The one it was told to join or is on; otherwise the strongest of the list.
    const there = known(w.sta.joined) && IN_RANGE[w.sta.joined] ? w.sta.joined : Object.keys(IN_RANGE).find(known);
    if (there) Object.assign(sta, { state: 'connected', ssid: there, ...IN_RANGE[there] });
    else Object.assign(sta, { state: 'waiting', ssid: w.sta.networks[0].ssid, problem: 'Network not found. Is it switched on and in range?', retryInS: elsewhere ? 14 : 0, waitsForPhones: !elsewhere });
  }
  return {
    ap: { on: left > 0, ssid: w.ap.ssid, ip: '192.168.4.1', clients: elsewhere ? 0 : 1, offInS: Number.isFinite(left) ? Math.ceil(left / 1000) : 0 },
    sta, channel: 1, hostname: w.hostname,
  };
}

const MOCK_RELEASE = {
  version: '0.4.0', name: 'Sniffer, bit alerts and online updates', published: '2026-12-10T20:15:00Z', size: 1619271, sha256: true,
  // As GitHub's generated notes (release.yml: --generate-notes) arrive: Markdown, CRLF.
  notes: [
    '<!-- Release notes generated using configuration in .github/release.yml at v0.4.0 -->',
    '',
    "## What's Changed",
    '* CAN sniffer on the new CAN tab by @Hyla15 in https://github.com/Hyla15/canchecked-screen/pull/2',
    '* Alerts on single bits, such as the `protection_flags`',
    '* Updates from GitHub, see [the Update tab](https://github.com/Hyla15/canchecked-screen#readme)',
    '',
    '',
    '**Full Changelog**: https://github.com/Hyla15/canchecked-screen/compare/v0.3.0...v0.4.0',
  ].join('\r\n'),
};

// As dash::installProblem.
if (process.env.MOCK_RELEASE === 'nohash') {
  MOCK_RELEASE.sha256 = false;
  MOCK_RELEASE.problem = `GitHub lists no SHA-256 for the firmware of version ${MOCK_RELEASE.version}, so the dashboard cannot check the download and does not install it.`;
}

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
    // Like a weak Wi-Fi: the connection to GitHub drops at 40 %, and after a pause the
    // download continues where it stopped (src/ota/online_update.cpp).
    const t = now - o.started;
    const breakAt = 0.4 * 6000;
    const pause = 2500;
    o.retrying = t >= breakAt && t < breakAt + pause;
    o.resumes = t >= breakAt + pause ? 1 : 0;
    const active = t < breakAt ? t : Math.max(breakAt, t - pause);
    o.received = Math.min(MOCK_RELEASE.size, Math.round(active / 6000 * MOCK_RELEASE.size));
    if (o.received >= MOCK_RELEASE.size && t > 7000 + pause) {
      o.state = 'installed';
      restartInto(MOCK_RELEASE.version, 3000);
      setTimeout(() => { state.online = { state: 'upToDate', checkedAt: Date.now(), until: 0, received: 0, message: '', manual: false }; }, 3000);
    }
  }
  const out = { repo: 'Hyla15/canchecked-screen', internet: hasInternet(), state: o.state, manual: o.manual };
  if (o.checkedAt) out.checkedAgoS = Math.round((now - o.checkedAt) / 1000);
  if (o.message) out.message = o.message;
  if (release && (o.state === 'available' || o.state === 'upToDate' || o.state === 'downloading' || o.state === 'installed')) {
    out.latest = { ...release, newer: compareVersions(release.version, state.update.version) > 0 };
  }
  if (o.state === 'downloading' || o.state === 'installed') {
    if (out.latest) delete out.latest.notes;  // the firmware leaves them out while it downloads
    Object.assign(out, { received: o.received, total: MOCK_RELEASE.size, resumes: o.resumes || 0, ...(o.retrying ? { retrying: true } : {}) });
  }
  return out;
}

// The dashboard restarts in `inMs` and answers again `downMs` after that: its uptime starts again.
function restartIn(inMs, downMs) {
  state.downUntil = Date.now() + inMs + downMs;
  state.bootAt = Date.now() + inMs;
  setTimeout(restarted, inMs).unref();
}

// What is only in the dashboard's memory: a page starts a new session by itself after it.
function restarted() {
  access.restart();
  newLiveKey();
}

// The firmware `version` is ready: it restarts in `inMs` from the other slot, and is on trial
// for 9 s once it answers.
function restartInto(version, inMs = 2000) {
  const from = state.update.version;
  const running = state.update.running === 'app0' ? 'app1' : 'app0';
  state.update = { ...state.update, from, version, running, pendingUntil: Date.now() + inMs + 5000 + 9000, last: null };
  restartIn(inMs, 5000);
  return { ok: true, version, from, restartInMs: inMs };
}

function updateState() {
  const u = state.update;
  if (u.pendingUntil && Date.now() > u.pendingUntil) {
    u.pendingUntil = 0;
    u.last = { result: 'installed', version: u.version, from: u.from };
  }
  return {
    version: u.version, built: u.built, app: 'canchecked-screen', hw: 'esp32s3-16mb', chipId: 9,
    running: u.running, next: u.running === 'app0' ? 'app1' : 'app0', maxBytes: 3 * 1024 * 1024,
    ...(u.from && !u.pendingUntil ? { previous: { version: u.from } } : {}),
    pendingVerify: !!u.pendingUntil, uploading: false, received: 0, total: 0, ...(u.last ? { last: u.last } : {}),
    online: onlineState(),
  };
}

// ---- HTTP -----------------------------------------------------------------------------

// As dash::checkRequest (dashcore/request_guard): the answer when a request is refused, or null. `coded`:
// from another network, what its code is (Access.check).
async function refusal(req, path, coded) {
  const w = state.wifi;
  const change = req.method !== 'GET';
  const error = (status, text, extra) => [status, { ok: false, error: text, ...extra }];
  if (!elsewhere) {
    if (!isOwnHost(req)) return error(403, `The dashboard only answers at its own address: open http://192.168.4.1/ or http://${w.hostname}.local/.`);
  } else if (!w.page.open) {
    return error(403, 'This page is closed on this network.', { lock: 'closed' });
  }
  if (change && !isApiContentType(req.headers['content-type'])) {
    return error(415, 'The dashboard only accepts changes sent by its own page (as application/json or application/octet-stream).');
  }
  if (elsewhere) {
    if (change && ['/api/login', '/api/login/challenge', '/api/session'].includes(path)) return null;
    if (coded.state === 'none') return access.locked('login', 'Log in first.');
    if (coded.state === 'unknown') return access.needsSession();
    if (coded.state === 'repeated') return access.repeated(coded);
    // As dash::onlyOnOwnWifi.
    if (change && path === '/api/update') {
      return error(403, "A firmware file can only be installed on the dashboard's own Wi-Fi. Installing from the internet works from here.");
    }
    if (change && ['/api/wifi/logout', '/api/storage/erase'].includes(path)) return error(403, "This can only be done on the dashboard's own Wi-Fi.");
  }
  if (change && storage === 'error' && !WORKS_WITHOUT_STORAGE.has(path)) return error(503, `${NOT_OPEN} Nothing can be saved now.`);
  return null;
}

// As dash::worksWithoutStorage.
const WORKS_WITHOUT_STORAGE = new Set(['/api/storage/erase', '/api/update', '/api/login', '/api/login/challenge', '/api/session', '/api/restart',
  '/api/time', '/api/demo', '/api/page', '/api/nav', '/api/preview', '/api/frames/reset', '/api/wifi/scan', '/api/crash',
  '/api/update/check']);

// The names of the dashboard, and those of the mock itself: localhost or the address it was
// reached at.
function isOwnHost(req) {
  const host = String(req.headers.host || '').toLowerCase().replace(/:\d+$/, '').replace(/\.$/, '');
  const { hostname } = state.wifi;
  const own = String(req.socket.localAddress || '').replace('::ffff:', '');
  return ['', '192.168.4.1', hostname, `${hostname}.local`, 'localhost', own, `[${own}]`].includes(host);
}

function send(res, status, obj) {
  if (res.coded) access.answered(res.coded, status, obj);
  res.writeHead(status, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' });
  res.end(JSON.stringify(obj));
}
const fail = (res, status, error) => send(res, status, { ok: false, error });

function isApiContentType(header) {
  const type = String(header || '').split(';')[0].trim().toLowerCase();
  return type === 'application/json' || type === 'application/octet-stream';
}

// An uploaded animation (startup picture, page background), checked as the firmware does
// (src/web/animation_upload.cpp); `store(data)` keeps it. `what` names it in the messages.
async function receiveAnimation(req, what, store) {
  let data;
  try {
    data = await body(req, MAX_UPLOAD_BYTES);
  } catch (e) {
    return [413, { ok: false, error: `The ${what} is larger than ${MAX_UPLOAD_BYTES / (1024 * 1024)} MB, too large for the dashboard.` }];
  }
  if (!data.length) return [400, { ok: false, error: 'The file is empty.' }];
  if (!logs.canMakeRoom(data.length + SPARE)) return [507, { ok: false, error: noRoom() }];
  let anim;
  try {
    anim = decodeAnimation(new Uint8Array(data));
    for (let i = 0; i < anim.frameCount; i++) anim.frame(i);
    const screen = screenOf(state.device);
    if (anim.width > screen.w || anim.height > screen.h) throw new Error(`larger than the screen (${screen.w} x ${screen.h})`);
  } catch (e) {
    return [400, { ok: false, error: `The dashboard cannot show this file: ${e.message}.` }];
  }
  logs.makeRoom(data.length + SPARE);  // only now that it is known to be good
  store(data);
  return { ok: true, size: data.length, width: anim.width, height: anim.height, frames: anim.frameCount, frameMs: anim.frameMs };
}

// As the firmware says it (src/web/http.cpp checkUpload).
const SPARE = 64 * 1024;
function noRoom() {
  return `Not enough room on the dashboard (${Math.floor((logs.free() - logs.used()) / 1024)} KB free). Delete a background or a profile you no longer use.`;
}

// What is free for pictures: LittleFS is about 9.9 MB on the board; the profiles and the rest
// take some.
function backgroundRoom() {
  return FS_TOTAL - fsUsed();  // with what the logs have: they make way
}

async function body(req, limit = 4 * 1024 * 1024) {
  if (req.content) {  // read already, to compare it with the request's code
    if (req.content.length > limit) throw new Error('too large');
    return req.content;
  }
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

// A display.json, or the answer to one that is larger than the dashboard takes (api_screen.cpp
// kMaxScreenJson).
const MAX_SCREEN_JSON = 96 * 1024;
async function screenJson(req) {
  const bytes = await body(req);
  if (bytes.length > MAX_SCREEN_JSON) return { refused: [413, { ok: false, error: 'The request is too large.' }] };
  return { cfg: JSON.parse(bytes.toString('utf8') || '{}') };
}

// ---- profiles API ---------------------------------------------------------------------

const VALID_ID = /^[a-z0-9_-]{1,32}$/;

function fileParams(url) {
  const id = url.searchParams.get('id') || '';
  const name = url.searchParams.get('name') || '';
  if (!VALID_ID.test(id)) return [400, { ok: false, error: 'A profile id uses a to z, 0 to 9, _ and -, at most 32 characters.' }];
  if (!PROFILE_FILES.includes(name)) return [400, { ok: false, error: 'A profile has profile.json, signals.json, mapping.json and source.dbc.' }];
  return { id, name };
}

function profileList() {
  return index.order.map((id) => {
    const files = store.get(id);
    const p = jsonOf(files.get('profile.json'));
    const can = { bitrate: 500000, bitrateMode: 'auto', ...(p.can || {}) };
    return {
      id, name: p.name || id, active: id === index.active, hasDbc: !!p.source, fileName: p.source?.fileName || '',
      version: p.source?.version || '', size: p.source?.size || 0, createdAt: p.createdAt || '', updatedAt: p.updatedAt || '',
      bitrate: can.bitrate, autoBitrate: can.bitrateMode !== 'fixed',
    };
  });
}

function builtinList() {
  return SEED_IDS.map((id) => ({ id, name: jsonOf(seedFiles.get(id).get('profile.json')).name, installed: store.has(id) }));
}

// As profiles::commit() on the dashboard: the profile as it will be must load.
function commitProfile(id, names) {
  for (const n of names) {
    if (!PROFILE_FILES.includes(n)) throw new Error(`'${n}' is not a profile file.`);
    if (!staged.has(`${id}/${n}`)) throw new Error(`${n} was not uploaded (or the upload broke off). Try again.`);
  }
  const known = store.has(id);
  if (!known && !names.length) throw new Error(`There is no profile '${id}'.`);
  const files = new Map(store.get(id) || []);
  for (const n of names) files.set(n, staged.get(`${id}/${n}`));
  const read = (n) => {
    if (!files.has(n)) throw new Error(`The profile has no ${n}.`);
    try {
      return jsonOf(files.get(n));
    } catch (e) {
      throw new Error(`The profile cannot be used (${n}: ${e.message}).`);
    }
  };
  const profile = read('profile.json');
  const mapping = normalizeMapping(read('mapping.json'));
  const signals = read('signals.json');
  if (profile.schema !== 1 || mapping.schema !== 1) throw new Error('The profile cannot be used (unsupported schema).');
  if (profile.id !== id) throw new Error(`This profile.json is for profile '${profile.id}', not '${id}'.`);
  if (Buffer.byteLength(profile.name || '') > 64) throw new Error('The profile name is longer than 64 bytes.');
  if (profile.can?.bitrate !== undefined && !CAN_BITRATES.includes(profile.can.bitrate)) {
    throw new Error('The profile cannot be used (profile.json: the CAN bitrate must be 125000, 250000, 500000 or 1000000).');
  }
  if (!Array.isArray(signals.messages)) throw new Error('The profile cannot be used (signals.json: no messages).');
  for (const n of [...staged.keys()].filter((k) => k.startsWith(`${id}/`))) staged.delete(n);
  store.set(id, files);
  if (!known) index.order.push(id);
  return { created: !known, warnings: profileWarnings({ profile, mapping, signals }) };
}

const routes = {
  'GET /api/catalog': () => {
    const p = active();
    const can = { bitrate: 500000, bitrateMode: 'auto', ...(p.profile.can || {}) };
    const values = catalog();
    return {
      gen: state.gen, pg: state.pg,
      profile: {
        id: p.id, name: p.profile.name || '', fromSeed: false, problem: profileProblem(), bitrate: can.bitrate,
        autoBitrate: can.bitrateMode !== 'fixed', warnings: profileWarnings(p),
      },
      values,
      channels: CHANNELS.map((c) => ({
        id: c.id, label: c.label, unit: c.unit, decimals: c.decimals,
        mapped: values.some((v) => v.key === c.id && v.available),
      })),
    };
  },
  'GET /api/profiles': () => (storage === 'error' ? [500, { ok: false, error: NOT_OPEN }] : {
    active: index.active, profiles: profileList(), builtins: builtinList(), fsUsed: fsUsed(), fsTotal: FS_TOTAL, maxFile: MAX_FILE,
    gen: state.gen, pg: state.pg, loaded: loadedInfo(),
  }),
  // As profiles::addBuiltin(): the built-in copy, staged and committed like an upload.
  'POST /api/profiles/builtin': async (req) => {
    const { id } = await json(req);
    if (!seedFiles.has(id)) return [404, { ok: false, error: `There is no built-in profile '${id}'.` }];
    if (store.has(id)) return [409, { ok: false, error: `A profile '${id}' is in the list already.` }];
    for (const [n, data] of seedFiles.get(id)) staged.set(`${id}/${n}`, data);
    const result = commitProfile(id, PROFILE_FILES);
    return { ok: true, ...result, gen: state.gen, pg: state.pg, loaded: loadedInfo() };
  },
  'POST /api/profiles/active': async (req) => {
    const { id } = await json(req);
    if (!store.has(id)) return [400, { ok: false, error: `There is no profile '${id}'.` }];
    index.active = id;
    profileChanged();
    return { ok: true, gen: state.gen, pg: state.pg, loaded: loadedInfo() };
  },
  'PUT /api/profiles/file': async (req, url) => {
    const f = fileParams(url);
    if (Array.isArray(f)) return f;
    const whole = f.name === 'profile.json' || f.name === 'mapping.json';
    let data;
    try {
      data = await body(req, whole ? MAX_WHOLE : MAX_FILE);
    } catch (e) {
      return [413, { ok: false, error: `The file is larger than ${whole ? '512 KB' : '4 MB'}, too large for the dashboard.` }];
    }
    if (!data.length) return [400, { ok: false, error: 'The file is empty.' }];
    if (!logs.canMakeRoom(data.length + SPARE)) return [507, { ok: false, error: noRoom() }];
    logs.makeRoom(data.length + SPARE);
    staged.set(`${f.id}/${f.name}`, data);
    return { ok: true, size: data.length };
  },
  'GET /api/profiles/file': (req, url) => {
    const f = fileParams(url);
    if (Array.isArray(f)) return f;
    const data = store.get(f.id)?.get(f.name);
    if (!data) return [404, { ok: false, error: `The profile has no ${f.name}.` }];
    return { raw: data, type: f.name.endsWith('.json') ? 'application/json' : 'application/octet-stream' };
  },
  'POST /api/profiles/commit': async (req) => {
    const { id, files = [], activate = false } = await json(req);
    if (!VALID_ID.test(id || '')) return [400, { ok: false, error: 'A profile id uses a to z, 0 to 9, _ and -, at most 32 characters.' }];
    let result;
    try {
      result = commitProfile(id, files);
    } catch (e) {
      return [400, { ok: false, error: e.message }];
    }
    if (activate) index.active = id;
    if (activate || id === index.active) profileChanged();
    return { ok: true, ...result, gen: state.gen, pg: state.pg, loaded: loadedInfo() };
  },
  'DELETE /api/profiles': (req, url) => {
    const id = url.searchParams.get('id') || '';
    if (!store.has(id)) return [400, { ok: false, error: `There is no profile '${id}'.` }];
    if (id === index.active) return [400, { ok: false, error: 'This is the active profile. Switch to another profile first.' }];
    if (!index.active) return [400, { ok: false, error: 'No profile is in use. Choose the one the dashboard must use first.' }];
    store.delete(id);
    index.order = index.order.filter((x) => x !== id);
    return { ok: true };
  },
  // Mock only: the DBC files of the test fixtures, to try uploads from the page.
  'GET /__fixtures': (req, url) => {
    const name = url.searchParams.get('name') || '';
    if (!MOCK_FILES.has(name)) return [404, { ok: false, error: 'Not found.' }];
    return readFile(join(root, 'test/fixtures', name)).then((raw) => ({ raw, type: 'application/octet-stream' }));
  },
  ...Object.fromEntries(ANIMALS.map(({ value }) => [`GET /api/startup/${value}`,
    () => readFile(join(root, `assets/boot/${value}.anim`)).then((raw) => ({ raw, type: 'application/octet-stream' }))])),
  // Your own startup animation, checked as the firmware does (src/web/api_screen.cpp).
  'GET /api/startup/custom': () => (state.startupCustom
    ? { raw: state.startupCustom, type: 'application/octet-stream' }
    : [404, { ok: false, error: 'No picture has been uploaded.' }]),
  'PUT /api/startup/custom': (req) => receiveAnimation(req, 'animation', (data) => {
    state.startupCustom = data;
  }),
  'DELETE /api/startup/custom': () => {
    state.startupCustom = null;
    return { ok: true };
  },
  // The animals of the page backgrounds (built into the firmware).
  ...Object.fromEntries(CRITTERS.map((animal) => [`GET /api/critters/${animal}`,
    () => readFile(join(root, `assets/critters/${animal}.anim`)).then((raw) => ({ raw, type: 'application/octet-stream' }))])),
  // Page backgrounds: pictures and GIFs, checked as the firmware does.
  'GET /api/background': () => ({
    max: BACKGROUND_FILES.length, maxBytes: MAX_UPLOAD_BYTES, free: backgroundRoom(),
    files: [...state.backgrounds.entries()].map(([id, data]) => {
      const a = decodeAnimation(new Uint8Array(data));
      return { id, size: data.length, width: a.width, height: a.height, frames: a.frameCount, frameMs: a.frameMs };
    }),
  }),
  ...Object.fromEntries(BACKGROUND_FILES.flatMap((id) => [
    // ?first=1: only its first frame, as a file of one frame (the small previews).
    [`GET /api/background/${id}`, (req, url) => (state.backgrounds.has(id)
      ? {
        raw: url.searchParams.get('first') === '1'
          ? Buffer.from(firstFrameFile(new Uint8Array(state.backgrounds.get(id))))
          : state.backgrounds.get(id),
        type: 'application/octet-stream',
      }
      : [404, { ok: false, error: 'No picture has been uploaded here.' }])],
    [`PUT /api/background/${id}`, async (req) => {
      const answer = await receiveAnimation(req, 'picture', (data) => state.backgrounds.set(id, data));
      return answer.ok ? { ...answer, id } : answer;
    }],
    [`DELETE /api/background/${id}`, () => {
      state.backgrounds.delete(id);
      return { ok: true };
    }],
  ])),
  'GET /api/screen': () => ({
    gen: state.gen, config: state.screen,
    warnings: safeMode ? ['Safe mode: the dashboard shows the standard pages. These are your stored settings; saving them leaves safe mode.'] : [],
  }),
  'PUT /api/screen': async (req) => {
    const { cfg, refused } = await screenJson(req);
    if (refused) return refused;
    if (!Array.isArray(cfg.pages) || !cfg.pages.length) return [400, { ok: false, error: 'display.json needs at least one page' }];
    const sources = () => JSON.stringify([usedKeys(state.screen).filter((k) => k.includes(':')).sort(), differencesOf(state.screen)]);
    const before = sources();
    if (safeMode) profileChanged();
    // As the firmware: without one of these the default applies, not what was there before.
    const { units, gaugeLook, stillWhileDriving, signalLostAlert, differences, coldEngine, pageRules, ...kept } = state.screen;
    state.screen = { ...kept, ...cfg, schema: 1 };
    state.screen.shiftLight = storedShiftLight(state.screen.shiftLight);
    state.screen.coldEngine = storedColdEngine(state.screen.coldEngine);
    if (!state.screen.coldEngine) delete state.screen.coldEngine;
    setPageRules(state.screen, normalizePageRules(state.screen.pageRules, state.screen.pages.length));
    state.screen.startup = normalizeStartup(state.screen.startup);
    // As the firmware: a custom page is stored normalized (unknown items dropped).
    for (const page of state.screen.pages) {
      if (page.custom) page.custom = normalizeCustom(page.custom, screenInfo());
    }
    state.screen.activePage = Math.min(state.screen.activePage || 0, state.screen.pages.length - 1);
    if (before !== sources()) state.pg++;
    state.gen++;
    return { ok: true, gen: state.gen, warnings: [] };
  },
  'POST /api/preview': async (req, url) => {
    const { cfg, refused } = await screenJson(req);
    if (refused) return refused;
    const index = Number(url.searchParams.get('page') ?? cfg.activePage ?? 0);
    if (!cfg.pages || !cfg.pages[index]) return [400, { ok: false, error: 'No such page.' }];
    return preview(cfg, index);
  },
  // What the correction maps have collected (src/web/api_maps.cpp).
  'GET /api/maps': () => ({ maps: maps.list() }),
  'DELETE /api/maps/*': (req, url) => (maps.clear(url.pathname.split('/').pop())
    ? { ok: true } : [404, { ok: false, error: 'There is no such map.' }]),
  // The logs (src/web/api_logs.cpp).
  'GET /api/logs': () => logs.status(),
  'GET /api/logs/*': (req, url) => logs.file(Number(url.pathname.split('/').pop())),
  'DELETE /api/logs/*': (req, url) => logs.remove(Number(url.pathname.split('/').pop())),
  'POST /api/logs/*': (req, url) => logs.post(url.pathname.slice('/api/logs/'.length)),
  'GET /api/layouts': () => ({
    screen: screenInfo(),
    layouts: LAYOUTS.map((l) => ({
      id: l.id, name: l.name, description: l.description, fits: true, round: true, rect: true,
      slots: l.slots.map(([name, kind, preferred]) => ({ name, kind, preferred })),
      settings: l.settings, preview: l.rects.map(rect),
    })),
  }),
  'GET /api/signals': () => (active().id ? active().signals : [404, { ok: false, error: 'The profile has no signal list.' }]),
  'GET /api/frames': () => mockFrames(),
  'POST /api/frames/reset': () => { framesResetAt = Date.now(); frameState.clear(); return { ok: true }; },
  'POST /api/page': async (req) => {
    const { index } = await json(req);
    if (!(index >= 0 && index < state.screen.pages.length)) return [400, { ok: false, error: 'That page does not exist (or the screen is busy).' }];
    choosePage(index);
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
    if (b.touch !== undefined && b.touch !== null) {
      if (typeof b.touch !== 'boolean') return [400, { ok: false, error: 'Touch is true or false.' }];
      state.device.touch = b.touch;
    }
    if (b.hot) {
      const { dim = state.device.hot.dim, limitC = state.device.hot.limitC } = b.hot;
      if (typeof dim !== 'boolean' || !Number.isInteger(limitC) || limitC < HOT.min || limitC > HOT.max) {
        return [400, { ok: false, error: 'Dimming when hot: dim is true or false, limitC 50 to 100.' }];
      }
      Object.assign(state.device.hot, { dim, limitC });
    }
    if (b.motion) {
      const { filter = state.device.motion.filter, turn = state.device.motion.turn } = b.motion;
      if (!FILTERS.some((f) => f.value === filter)) return [400, { ok: false, error: 'The filter is calm or quick.' }];
      if (!Number.isInteger(turn) || Math.abs(turn) > MAX_TURN) return [400, { ok: false, error: 'The screen is turned -180 to 180 degrees.' }];
      Object.assign(state.device.motion, { filter, turn });
    }
    return { ok: true, ...state.device };
  },
  'POST /api/device/level': () => {
    const problem = state.device.motion.sensor ? state.levelProblem : 'The motion sensor of the dashboard does not answer.';
    if (problem) return [409, { ok: false, error: problem }];
    state.device.motion.levelled = true;
    return { ok: true, ...state.device };
  },
  // Mock only: how the motion sensor is: { sensor, levelled, problem: why it cannot be levelled now }.
  'POST /__motion': async (req) => {
    const { problem, ...motion } = await json(req);
    if (problem !== undefined) state.levelProblem = problem;
    Object.assign(state.device.motion, motion);
    return { ok: true };
  },
  'GET /api/info': () => ({
    firmware: { version: state.update.version, built: state.update.built, web: WEB_BUILD, idf: 'v5.5.6', arduino: '3.3.13' },
    device: {
      chip: 'ESP32-S3', uptimeS: Math.floor((Date.now() - state.bootAt) / 1000), reset: safeMode ? 'crash' : 'powerOn', heapFree: 214000, heapMin: 188000, ownTempC: 47,
      psramFree: 8100000, fsUsed: storage === 'error' ? 0 : fsUsed(), fsTotal: storage === 'error' ? 0 : FS_TOTAL, storage, crashesInARow: crashes(), safeMode: !!safeMode,
      ...(safeMode ? { safeReason: `${crashes()} crashes in a row (the last: a crash)`, safeNoValues: safeMode === 'novalues' } : {}), crashReport: !!state.crash,
    },
    profile: { loaded: !!active().id, fromSeed: false, problem: profileProblem() },
    demo: state.demo, live: state.liveKey, wifi: wifiStatus(),
  }),
  'POST /api/login/challenge': () => {
    const { page } = state.wifi;
    if (!page.hash) return [409, { ok: false, error: 'The page has no password yet.' }];
    return { ok: true, challenge: access.challenge(), salt: page.salt, rounds: page.rounds };
  },
  'POST /api/login': async (req) => (elsewhere ? access.logIn(await json(req)) : { ok: true }),
  'POST /api/session': async (req) => (elsewhere ? access.startSession(await json(req)) : { ok: true }),
  // Mock only: the device moves to another network, or back to the dashboard's own Wi-Fi.
  'POST /__elsewhere': async (req) => {
    apLeftMs();  // it was needed until now
    elsewhere = !!(await json(req)).on;
    return { ok: true };
  },
  // Mock only: as after a restart, but without the wait.
  'POST /__restarted': () => {
    restarted();
    return { ok: true };
  },
  'GET /api/wifi': () => ({
    settings: {
      ap: { ssid: state.wifi.ap.ssid, mode: state.wifi.ap.mode, minutes: state.wifi.ap.minutes },
      sta: { enabled: state.wifi.sta.enabled, networks: state.wifi.sta.networks.map((n) => ({ ssid: n.ssid, hasPassword: !!n.password })) },
      page: { open: state.wifi.page.open, hasPassword: !!state.wifi.page.hash },
      hostname: state.wifi.hostname,
    },
    ownWifi: !elsewhere, status: wifiStatus(),
  }),
  'PUT /api/wifi': async (req) => {
    const p = await json(req);
    // As dash::wifiChangeNeedsOwnWifi.
    const needsOwnWifi = (p.page != null || p.ap != null || p.hostname != null ||
      (Array.isArray(p.sta && p.sta.networks) && p.sta.networks.some((n) => n && n.password != null)));
    if (elsewhere && needsOwnWifi) {
      return [403, { ok: false, error: "Passwords, the dashboard's own Wi-Fi, its name and who may open this page can only be changed on the dashboard's own Wi-Fi." }];
    }
    const w = structuredClone(state.wifi);
    if (p.ap) {
      if (p.ap.password !== undefined && (p.ap.password.length < 8 || p.ap.password.length > 63)) return [400, { ok: false, error: "The dashboard's Wi-Fi password must be 8 to 63 characters." }];
      if (p.ap.password === 'mx5dashboard') return [400, { ok: false, error: 'Every dashboard once had that password: choose another one.' }];
      Object.assign(w.ap, p.ap);
    }
    if (p.sta) {
      if (p.sta.enabled !== undefined) w.sta.enabled = !!p.sta.enabled;
      if (p.sta.networks) {
        const saved = (ssid) => (w.sta.networks.find((n) => n.ssid === ssid) || { password: '' }).password;
        w.sta.networks = p.sta.networks.map((n) => ({ ssid: n.ssid || '', password: n.password === undefined ? saved(n.ssid) : n.password }));
      }
      const list = w.sta.networks;
      const problem = (w.sta.enabled && !list.length && 'Add a network first.') ||
        (list.length > 3 && 'Three networks at most: remove one first.') ||
        (list.some((n) => !n.ssid || n.ssid.length > 32) && 'Enter the name of the network to join (up to 32 characters).') ||
        (new Set(list.map((n) => n.ssid)).size < list.length && 'That network is on the list twice.') ||
        (list.some((n) => n.password && n.password.length < 8) && 'A Wi-Fi password has at least 8 characters (leave it empty for an open network).');
      if (problem) return [400, { ok: false, error: problem }];
    }
    if (p.hostname !== undefined) {
      if (!/^[a-z0-9-]{1,32}$/.test(p.hostname)) return [400, { ok: false, error: 'The name may only use a to z, 0 to 9 and -.' }];
      w.hostname = p.hostname;
    }
    if (p.page) {
      if (p.page.open !== undefined) w.page.open = !!p.page.open;
      if (p.page.password) {
        if (p.page.password.length < 8 || p.page.password.length > 64) return [400, { ok: false, error: 'The password for the page must be 8 to 64 characters.' }];
        Object.assign(w.page, pageAccess(p.page.password));
      }
    }
    if (w.page.open && !w.page.hash) return [400, { ok: false, error: 'Choose a password for the page before you open it on another network.' }];
    if (w.page.open && w.sta.enabled && w.sta.networks.some((n) => !n.password)) return [400, { ok: false, error: 'The page cannot be open on a network without a Wi-Fi password: anybody can join it.' }];
    const other = JSON.stringify(w.page) !== JSON.stringify(state.wifi.page);
    state.wifi = w;
    if (other) accessChanged();
    return { ok: true };
  },
  'POST /api/wifi/logout': () => {
    const { page } = state.wifi;
    if (!page.hash) return [409, { ok: false, error: 'The page has no password yet.' }];
    page.devices = newDevices();
    accessChanged();
    return { ok: true };
  },
  'POST /api/wifi/join': async (req) => {
    const { ssid } = await json(req);
    const { sta } = state.wifi;
    if (!sta.enabled || !sta.networks.some((n) => n.ssid === ssid)) return [404, { ok: false, error: 'That network is not on the list.' }];
    sta.joined = ssid;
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
  'GET /api/crash': () => state.crash || [404, { ok: false, error: 'There is no crash report.' }],
  'DELETE /api/crash': () => { state.crash = null; return { ok: true }; },
  'GET /api/update': () => ({ ...updateState(), ownWifi: !elsewhere }),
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
    if (MOCK_RELEASE.problem) return [409, { ok: false, error: MOCK_RELEASE.problem }];
    Object.assign(state.online, { state: 'downloading', started: Date.now(), received: 0 });
    return { ok: true };
  },
  'POST /api/update': async (req) => {
    const bytes = new Uint8Array(await body(req, 4 * 1024 * 1024));
    const check = checkFirmware(bytes, { chipId: 9, app: 'canchecked-screen', hw: 'esp32s3-16mb' });
    if (!check.ok) return [400, { ok: false, error: check.error }];
    return restartInto(check.id.version);
  },
  'POST /api/update/previous': async (req) => {
    const { version } = await json(req);
    const { previous } = updateState();
    if (!previous) return [409, { ok: false, error: 'There is no previous firmware to go back to.' }];
    if (version !== previous.version) return [409, { ok: false, error: `The previous firmware is version ${previous.version}. Reload this page.` }];
    return restartInto(version);
  },
  'POST /api/demo': async (req) => { state.demo = !!(await json(req)).on; return { ok: true }; },
  'POST /api/restart': () => {
    restartIn(1000, 4000);
    if (safeMode) profileChanged();
    if (storage === 'new') storage = 'ok';
    return { ok: true };
  },
  'POST /api/storage/erase': async (req) => {
    if ((await json(req)).erase !== true) return [400, { ok: false, error: 'Give erase: true. Everything in the storage is lost.' }];
    if (storage !== 'error') return [409, { ok: false, error: 'The storage works, so there is no need to erase it.' }];
    storage = 'new';
    index.active = SEED_IDS[0];
    restartIn(1000, 4000);
    profileChanged();
    return { ok: true };
  },
  'GET /api/time': () => timeStatus(),
  'POST /api/time': async (req) => {
    const b = await json(req);
    if (!Number.isInteger(b.now) || b.now < Date.UTC(2025, 0, 1)) return [400, { ok: false, error: "The phone's clock is not set." }];
    if (b.tz && !/^[A-Za-z0-9<>+\-:,./]{1,63}$/.test(b.tz)) return [400, { ok: false, error: 'Unknown time zone.' }];
    const c = state.clock;
    const off = b.now - Date.now();
    if (c.offsetMs === null || Math.abs(off - c.offsetMs) > 1000) {
      c.offsetMs = off;
      c.source = 'phone';
      c.setAt = Date.now();
    }
    if (b.tz) {
      c.tz = b.tz;
      c.zone = String(b.zone || '');
    }
    return timeStatus();
  },
};

const maps = new MockMaps(() => state.screen, (key) => catalog().find((e) => e.key === key), () => {
  const cat = catalog();
  const now = Date.now();
  return { ...busValues(now, cat), ...motionValues(now) };
});
const logs = new MockLogs({
  screen: () => state.screen, entryOf: (key) => catalog().find((e) => e.key === key), now: maps.now, profile: () => active().profile.name || '',
  free: () => FS_TOTAL - fsUsed(),
});
if (option('free', '')) FS_TOTAL = fsUsed() + logs.used() + Number(option('free', '')) * 1024;
setInterval(() => {
  // A log goes sample by sample, however fast it plays: the maps count what they would have counted.
  if (replay) for (const ms of replay.advance(Date.now())) if (!state.demo) maps.step(ms);
  if (state.demo) return;
  if (!replay) maps.step(Date.now());
  logs.step();
}, 50).unref();

function timeStatus() {
  const c = state.clock;
  const valid = c.offsetMs !== null;
  return {
    valid, ...(valid ? { now: Date.now() + c.offsetMs } : {}), source: c.source,
    setAgoS: valid ? Math.floor((Date.now() - c.setAt) / 1000) : 0, zone: c.zone, tz: c.tz, rtc: true, rtcKept: false,
  };
}

function nav(a) {
  const n = state.screen.pages.length;
  if (a === 'left') choosePage((shownPage().page + n - 1) % n);
  else if (a === 'right') choosePage((shownPage().page + 1) % n);
  else if (a === 'up') state.device.brightness = Math.min(255, state.device.brightness + 32);
  else if (a === 'down') state.device.brightness = Math.max(8, state.device.brightness - 32);
  else if (a === 'mark') logs.mark();
  else if (a === 'record') logs.record(!logs.status().recording);
}

// The pages that switch by themselves, as dash::PageSwitcher in LayoutEngine: the page that was chosen
// stays state.screen.activePage. Safe mode has no rules.
const switcher = new PageSwitcher();

// The page on the screen now, and the number of the rule that shows it (0: none).
function shownPage(now = Date.now(), values = liveValues(now)) {
  const rules = safeMode ? [] : pageRulesOf(state.screen);
  const cat = { values: catalog() };
  switcher.configure(rules, rules.map((r) => ruleMargin(r, ruleScale(r.key, state.screen, cat))), now);
  const i = switcher.update(rules.map((r) => values[cat.values.findIndex((v) => v.key === r.key)] ?? null), now);
  return i < 0 ? { page: state.screen.activePage, rule: 0 } : { page: rules[i].page, rule: i + 1 };
}

// Someone chooses a page, with the knob, a swipe or the web page.
function choosePage(index) {
  shownPage();
  switcher.chosen(Date.now());
  state.screen.activePage = index;
  state.gen++;
}

// As dash::pagePolicy (dashcore/request_guard).
function pagePolicy(host = '') {
  const ws = /^[A-Za-z0-9.:-]{1,100}$/.test(host) ? ` ws://${host}` : '';
  return `default-src 'none'; script-src 'self'; style-src 'self'; img-src data:; connect-src 'self'${ws}; base-uri 'none'; form-action 'none'; frame-ancestors 'none'`;
}

const server = createServer(async (req, res) => {
  const url = new URL(req.url, 'http://localhost');
  if (Date.now() < state.downUntil) {
    req.socket.destroy();  // "restarting"
    return;
  }
  const name = url.pathname.replace(/^(\/api\/(?:maps|logs)\/).+/, '$1*');
  const handler = routes[`${req.method} ${name}`];
  if (handler && url.pathname.startsWith('/api/')) {
    const coded = elsewhere && state.wifi.page.open ? access.check(req) : null;
    const right = coded && coded.state === 'right';
    if (right) res.coded = coded;
    const route = `${req.method} ${name.replace(/^(\/api\/background\/).+/, '$1*')}`;
    const no = await refusal(req, url.pathname, coded) || (right ? await access.readContent(req, coded, route) : null);
    if (no) return send(res, ...no);
  }
  if (handler) {
    try {
      const out = await handler(req, url);
      if (Array.isArray(out)) send(res, out[0], out[1]);
      else if (out && out.raw) {
        if (res.coded) access.answered(res.coded, 200, null);
        res.writeHead(200, { 'Content-Type': out.type, 'Cache-Control': 'no-store' });
        res.end(out.raw);
      } else send(res, 200, out);
    } catch (e) {
      fail(res, 400, `Bad request: ${e.message}`);
    }
    return;
  }
  if (url.pathname.startsWith('/api/')) return fail(res, 404, 'Not found.');
  let file;
  try {
    file = url.pathname === '/' ? 'index.html' : decodeURIComponent(url.pathname);
  } catch (e) {
    return fail(res, 400, 'Bad request.');  // a broken %-escape; uncaught it stopped the mock
  }
  const path = normalize(join(WEB, file));
  if (!path.startsWith(WEB + sep)) return fail(res, 404, 'Not found.');
  try {
    const data = await readFile(path);
    res.writeHead(200, {
      'Content-Type': TYPES[extname(path)] || 'application/octet-stream', 'Cache-Control': 'no-cache',
      'Content-Security-Policy': pagePolicy(req.headers.host),
    });
    res.end(data);
  } catch (e) {
    fail(res, 404, 'Not found.');
  }
});

// ---- WebSocket (just enough: text frames, no fragmentation) ---------------------------

const sockets = new Set();  // that gave the live key: the others get nothing

// As net::accessGeneration(): whoever may use the page has changed.
function accessChanged() {
  access.forget();
  newLiveKey();
}

// A page has to ask /api/info again.
function newLiveKey() {
  state.liveKey = randomBytes(16).toString('hex');
  for (const s of sockets) s.destroy();
  sockets.clear();
}

server.on('upgrade', (req, socket) => {
  if (Date.now() < state.downUntil || new URL(req.url, 'http://localhost').pathname !== '/ws') {
    socket.destroy();
    return;
  }
  const accept = createHash('sha1').update(`${req.headers['sec-websocket-key']}258EAFA5-E914-47DA-95CA-C5AB0DC85B11`).digest('base64');
  socket.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`);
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
          if (msg.t !== 'key') continue;
          if (msg.key === state.liveKey) sockets.add(socket);
          else socket.destroy();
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

let liveTick = 0;
setInterval(() => {
  if (Date.now() < state.downUntil) {
    for (const s of sockets) s.destroy();
    sockets.clear();
    return;
  }
  if (SILENT) return;
  // Every second while firmware is being written, like web/server.cpp.
  if (state.online.state === 'downloading' && liveTick++ % 10 !== 0) return;
  const f = frame(live());
  for (const s of sockets) s.write(f);
}, 100);

server.listen(PORT, () => console.log(`Mock dashboard on http://localhost:${server.address().port}/ (${replay ? `replaying log ${replay.log.info.id}, ${replay.speed} times as fast; ` : ''}the car on the bus: ${ECU}${SKIP.size ? `, without ${[...SKIP].join(', ')}` : ''})`));
