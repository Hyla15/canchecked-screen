// A page of the screen as a file, to give to someone else (docs/profile-schema.md, "Page file"): made
// (makePageFile), read and checked (readPageFile), and put in someone's settings without changing
// anything that is there (planPage, openPage). Pure functions, tested with node (test/js/page_file.test.mjs); the
// questions and the pictures' way to the dashboard are in pages/display_share.js.
//
// Only what is named here goes into a file, so no Wi-Fi, password or setting of the device can slip in; and only
// what is named here comes out of one, as a file from someone else can hold anything.

import { decodeAnimation } from '../model/boot_anim.js';
import { BACKGROUND_FILES, normalizeBackground, storedBackground, usesFile } from '../model/background.js';
import { CUSTOM_ID, normalizeCustom } from '../model/custom_layout.js';
import { storedLook } from '../model/gauge_design.js';
import { designOf, designValues, normalizeStyle } from '../model/gauge.js';
import { keysOf } from '../model/gauge_values.js';
import { normalizeGradient } from '../model/gradient.js';
import { filesOf } from '../model/item_art.js';
import { normalizeAlign } from '../model/label_align.js';
import { renameInMap } from '../model/map_items.js';
import { MAX_DIFFERENCES, addDifference, differenceKey, differenceOf, differencesOf, fromCan, isDifference, isKey } from '../model/own_values.js';
import {
  ALERT_STYLES, DEFAULT_THEME, MAX_ALERTS, MAX_ALERT_FOR_S, MAX_ALERT_SHOW_S, MAX_ALERT_TEXT, MAX_PAGES,
  canonical, clone, indexOfValue, lookOf, removePage, themeOf, truncateUtf8,
} from '../model/screen.js';
import { SHOWN_UNITS } from './units.js';
import { base64ToBytes, bytesToBase64 } from './files.js';
import { sha256Hex } from './sha256.js';

export const PAGE_FORMAT = 'canchecked-page';
export const PAGE_SCHEMA = 1;
// A page has five pictures at most, of 2 MB each.
export const MAX_PAGE_FILE_BYTES = 16 * 1024 * 1024;
const MAX_TEXT = 64;  // bytes of a label or a unit
const MAX_SLOTS = 16;

const HEX = /^#[0-9a-f]{6}$/i;
const isObject = (v) => !!v && typeof v === 'object' && !Array.isArray(v);
const text = (v, max = MAX_TEXT) => (typeof v === 'string' ? truncateUtf8(v, max) : '');
const number = (v) => typeof v === 'number' && Number.isFinite(Math.fround(v));
const ms = (v, most) => (number(v) && v > 0 ? Math.min(most, Math.floor(v)) : 0);

// ---- what is in a file ---------------------------------------------------------------

function cleanCondition(c) {
  if (!isObject(c) || !isKey(c.key) || !number(c.limit)) return null;
  return { key: c.key, when: c.when === 'below' ? 'below' : 'above', limit: c.limit };
}

// An alert, or null when it is not complete.
function cleanAlert(a) {
  if (!isObject(a) || !ALERT_STYLES.some((s) => s.value === a.style)) return null;
  const out = { when: ['below', 'bit'].includes(a.when) ? a.when : 'above' };
  if (out.when === 'bit') {
    if (!Number.isInteger(a.bit) || a.bit < 0 || a.bit > 31) return null;
    out.bit = a.bit;
  } else {
    if (!number(a.limit)) return null;
    out.limit = a.limit;
  }
  out.style = a.style;
  if (HEX.test(a.color)) out.color = a.color.toUpperCase();
  if (text(a.text, MAX_ALERT_TEXT)) out.text = text(a.text, MAX_ALERT_TEXT);
  if (a.if !== undefined) {
    out.if = cleanCondition(a.if);
    if (!out.if) return null;  // without its condition it would be another alert
  }
  for (const [key, most] of [['forMs', MAX_ALERT_FOR_S], ['keepMs', MAX_ALERT_SHOW_S], ['showMs', MAX_ALERT_SHOW_S]]) {
    const v = ms(a[key], most * 1000);
    if (v) out[key] = v;
  }
  if (a.otherPages === false) out.otherPages = false;
  return out;
}

// What a person set for a value; not whether it is on.
function cleanValue(v) {
  const out = { key: v.key };
  if (text(v.label)) out.label = text(v.label);
  if (text(v.unit)) out.unit = text(v.unit);
  if (SHOWN_UNITS.some((u) => u.id === v.showIn)) out.showIn = v.showIn;
  if (Number.isInteger(v.decimals) && v.decimals >= 0 && v.decimals <= 6) out.decimals = v.decimals;
  if (v.peak === 'max' || v.peak === 'min') out.peak = v.peak;
  for (const end of ['gaugeMin', 'gaugeMax']) if (number(v[end])) out[end] = v[end];
  const gradient = normalizeGradient(v.gradient);
  if (gradient) out.gradient = gradient;
  const alerts = (Array.isArray(v.alerts) ? v.alerts : []).map(cleanAlert).filter(Boolean).slice(0, MAX_ALERTS);
  if (alerts.length) out.alerts = alerts;
  return out;
}

const cleanTheme = (t) => Object.fromEntries(Object.entries(DEFAULT_THEME).map(([k, def]) => [k, HEX.test(t?.[k]) ? t[k].toUpperCase() : def]));

// The look of the gauges without one of their own: never a design for more values.
function cleanLook(look) {
  const stored = isObject(look) ? storedLook(look) : null;
  return stored && designValues(designOf(stored)) === 1 ? stored : { design: 'classic' };
}

// The page itself: what its layout needs, not the layouts it had before.
function cleanPage(page, screen) {
  const out = { layout: String(page.layout), assign: 'auto', settings: {} };
  if (out.layout === CUSTOM_ID) {
    const items = Array.isArray(page.custom?.items) ? page.custom.items.filter(isObject) : [];
    out.custom = normalizeCustom({ ...page.custom, items }, screen);
  } else {
    out.assign = (Array.isArray(page.assign) ? page.assign : []).slice(0, MAX_SLOTS).map((k) => (typeof k === 'string' ? k : ''));
    for (const [k, v] of Object.entries(isObject(page.settings) ? page.settings : {})) {
      if (/^[A-Za-z][A-Za-z0-9]{0,31}$/.test(k) && k !== 'constructor' && (number(v) || typeof v === 'boolean')) out.settings[k] = v;
    }
    const styles = (Array.isArray(page.styles) ? page.styles : []).slice(0, MAX_SLOTS).map(normalizeStyle);
    if (styles.some((s) => s !== 'number')) out.styles = styles;
    const aligns = (Array.isArray(page.labelAligns) ? page.labelAligns : []).slice(0, MAX_SLOTS).map(normalizeAlign);
    if (aligns.some((a) => a !== 'center')) out.labelAligns = aligns;
  }
  const background = storedBackground(page.background);
  if (background) out.background = background;
  return out;
}

// The values a page shows, without doubles.
export const pageKeys = (page) => [...new Set((page.layout === CUSTOM_ID ? page.custom.items.flatMap(keysOf) : page.assign).filter(Boolean))];

// Those that the conditions of `values`' alerts look at.
const conditionKeys = (values) => values.flatMap((v) => (v.alerts || []).map((a) => a.if?.key).filter(Boolean));

// Takes the pictures out of `page` that `has(id)` does not know.
function withoutPictures(page, has) {
  const b = normalizeBackground(page.background);
  if (usesFile(b) && !has(b.file)) {
    const rest = storedBackground({ ...b, type: 'theme', file: '' });
    if (rest) page.background = rest;
    else delete page.background;
  }
  if (page.custom) page.custom.items = page.custom.items.filter((it) => it.type !== 'picture' || has(String(it.file)));
}

/**
 * The file of page `index` of `cfg`. `keys`: the value in each place of a fixed layout as it is now, so that a
 * page with automatic values shows the same ones elsewhere. `pictures`: a Map of the pictures' bytes by id; one that is not
 * in it is left out of the page. `nameOf(key)`: what a value is called, for who does not have it.
 */
export function makePageFile({ cfg, index, keys, pictures = new Map(), nameOf = (key) => key, screen, savedAt = '' }) {
  const from = cfg.pages[index];
  const page = cleanPage(Array.isArray(from.assign) || !keys ? from : { ...from, assign: keys }, screen);
  withoutPictures(page, (id) => pictures.has(id));
  const onPage = pageKeys(page);
  const values = onPage.map((key) => cfg.values.find((v) => v.key === key)).filter(Boolean).map(cleanValue);
  const all = [...new Set([...onPage, ...conditionKeys(values)])];
  const differences = all.map((key) => differenceOf(key, cfg)).filter(Boolean).map(({ id, a, b }) => ({ id, a, b }));
  const named = [...new Set([...all, ...differences.flatMap((d) => [d.a, d.b])])];
  return {
    format: PAGE_FORMAT, schema: PAGE_SCHEMA, savedAt,
    screen: { w: screen.w, h: screen.h },
    page, theme: cleanTheme(themeOf(cfg, from)), gaugeLook: cleanLook(lookOf(cfg, from)),
    values, differences,
    names: Object.fromEntries(named.map((key) => [key, text(nameOf(key))])),
    pictures: Object.fromEntries(filesOf(page).map((id) => [id, { sha256: sha256Hex(pictures.get(id)), data: bytesToBase64(pictures.get(id)) }])),
  };
}

export const pageFileName = (index) => `page-${index + 1}.page.json`;

const damaged = (what) => new Error(`This file is damaged: ${what}. Nothing was changed.`);

/**
 * Reads a page file. Throws an English message when it cannot be used, so that nothing is taken from half a
 * file. Returns { page, theme, gaugeLook, values, differences, names, pictures }, cleaned; `pictures` is a Map of
 * { bytes, width, height, frames } by id. `layouts`: the ids of the fixed layouts this dashboard has.
 */
export function readPageFile(json, dashboard) {
  if (json.length > MAX_PAGE_FILE_BYTES) throw new Error('This file is too large to be a page.');
  try {
    return readPage(json, dashboard);
  } catch (e) {
    // A list where a colour should be, or an object for a size: the functions that clean a page of our own do not
    // expect those, and say so with a TypeError.
    throw e.constructor === Error ? e : damaged('something in it is not what it should be');
  }
}

function readPage(json, { layouts, screen }) {
  let doc;
  try {
    doc = JSON.parse(json);
  } catch (e) {
    throw new Error('This is not a page, or only a part of one (it is not JSON). Nothing was changed.');
  }
  if (isObject(doc) && doc.format === 'canchecked-backup') throw new Error('This is a backup, not a page. Put it back on the Update tab.');
  if (isObject(doc) && doc.format === 'canchecked-profile') throw new Error('This file holds a profile, not a page. Import it on the Profiles tab.');
  if (!isObject(doc) || doc.format !== PAGE_FORMAT) throw new Error('This is not a page of a dashboard.');
  if (!Number.isInteger(doc.schema) || doc.schema < 1) throw damaged('it does not say which version it is');
  if (doc.schema > PAGE_SCHEMA) throw new Error('This page was saved by a newer version. Update the dashboard first.');
  if (!isObject(doc.page) || typeof doc.page.layout !== 'string') throw damaged('it has no page');
  if (doc.page.layout !== CUSTOM_ID && !layouts.includes(doc.page.layout)) throw new Error('This page has a layout that this dashboard does not know. Update the dashboard first.');
  if (doc.page.layout === CUSTOM_ID ? !Array.isArray(doc.page.custom?.items) : !Array.isArray(doc.page.assign)) throw damaged('its page is not complete');
  const made = isObject(doc.screen) && [doc.screen.w, doc.screen.h].every((n) => Number.isInteger(n) && n >= 64 && n <= 2048) ? doc.screen : screen;
  const page = cleanPage(doc.page, made);

  const differences = [];
  for (const d of Array.isArray(doc.differences) ? doc.differences : []) {
    const ok = isObject(d) && Number.isInteger(d.id) && d.id >= 1 && d.id <= MAX_DIFFERENCES && [d.a, d.b].every((k) => isKey(k) && fromCan(k)) && d.a !== d.b;
    if (!ok || differences.some((x) => x.id === d.id)) throw damaged('one of its differences is not right');
    differences.push({ id: d.id, a: d.a, b: d.b });
  }
  const onPage = pageKeys(page);
  const values = [];
  for (const v of Array.isArray(doc.values) ? doc.values : []) {
    if (isObject(v) && onPage.includes(v.key) && !values.some((x) => x.key === v.key)) values.push(cleanValue(v));
  }
  for (const key of [...onPage, ...conditionKeys(values)]) {
    if (!isKey(key)) throw damaged('it shows a value that does not exist');
    if (isDifference(key) && !differences.some((d) => differenceKey(d.id) === key)) throw damaged('it does not say what one of its differences is of');
  }

  const pictures = new Map();
  for (const id of filesOf(page)) {
    const p = isObject(doc.pictures) && Object.hasOwn(doc.pictures, id) ? doc.pictures[id] : null;
    try {
      const bytes = base64ToBytes(p.data);
      if (sha256Hex(bytes) !== p.sha256) throw new Error('changed');
      const a = decodeAnimation(bytes);
      pictures.set(id, { bytes, width: a.width, height: a.height, frames: a.frameCount });
    } catch (e) {
      throw damaged('one of its pictures is missing or broken');
    }
  }
  const names = {};
  for (const key of [...onPage, ...conditionKeys(values), ...differences.flatMap((d) => [d.a, d.b])]) {
    const name = isObject(doc.names) && Object.hasOwn(doc.names, key) ? text(doc.names[key]) : '';
    names[key] = name || key.replace(/^x?\d+:/, '');
  }
  return { page, theme: cleanTheme(doc.theme), gaugeLook: cleanLook(doc.gaugeLook), values, differences, names, pictures };
}

// ---- into someone's settings ---------------------------------------------------------

/**
 * What opening `file` in the settings `cfg` means. `known(key)`: whether the profile has a value that comes from
 * the CAN bus (the G-forces are always there). Returns
 *  - `full`: all pages are in use, so one has to go;
 *  - `values`: per value on the page { key, name, known, listed, off, noRoom }: `listed`: it is in the value list already, so
 *    its settings stay; `off`: it is switched off there; `noRoom`: a difference for which there is no number left;
 *  - `alerts`: { id, key, alert, listed, noRoom }: what someone can take over; `noRoom`: the value has as many as it can have.
 */
export function planPage(file, cfg, known) {
  let free = MAX_DIFFERENCES - differencesOf(cfg).length;
  const here = new Map();  // key in the file -> key here, '' without room
  for (const key of new Set([...pageKeys(file.page), ...conditionKeys(file.values)])) {
    const d = differenceIn(file, key);
    if (!d) here.set(key, key);
    else if (sameDifference(cfg, d)) here.set(key, sameDifference(cfg, d));
    else here.set(key, free-- > 0 ? 'new' : '');
  }
  const has = (key) => {
    const d = differenceIn(file, key);
    return d ? known(d.a) && known(d.b) : !fromCan(key) || known(key);
  };
  const listed = (key) => cfg.values.find((v) => v.key === here.get(key));
  return {
    full: cfg.pages.length >= MAX_PAGES,
    values: pageKeys(file.page).map((key) => ({
      key, name: file.names[key], known: has(key), listed: !!listed(key), off: listed(key)?.enabled === false, noRoom: here.get(key) === '',
    })),
    alerts: file.values.flatMap((v) => (v.alerts || []).map((alert, i) => ({
      id: `${v.key}#${i}`, key: v.key, alert, listed: !!listed(v.key), noRoom: (listed(v.key)?.alerts?.length || 0) >= MAX_ALERTS,
    }))),
  };
}

const differenceIn = (file, key) => (isDifference(key) ? file.differences.find((d) => differenceKey(d.id) === key) : null);
function sameDifference(cfg, { a, b }) {
  const d = differencesOf(cfg).find((x) => x.a === a && x.b === b);
  return d && differenceKey(d.id);
}

/**
 * Adds the page of `file` to the settings `cfg` and returns its index. Nothing that is there changes, but for the page
 * `replace` when there is one.
 *  - `choices`: another value for one of the page, by its key in the file; '': its place stays empty;
 *  - `alerts`: the ids (planPage) of the alerts to take over, none without them;
 *  - `files`: where each picture is on this dashboard, a Map by its id in the file; one that is not in it is left out.
 */
export function openPage(cfg, file, { choices = {}, alerts = [], files = new Map(), replace = null } = {}) {
  if (replace !== null) removePage(cfg, replace);
  if (cfg.pages.length >= MAX_PAGES) return -1;
  const chosen = (key) => (Object.hasOwn(choices, key) ? choices[key] : undefined);
  const wanted = new Set(alerts);
  const taken = file.values.map((v) => ({ ...v, alerts: chosen(v.key) === undefined ? (v.alerts || []).filter((_, i) => wanted.has(`${v.key}#${i}`)) : [] }));

  // Each value under the name it has here. A difference of two values has another number here.
  const here = new Map();
  for (const key of [...pageKeys(file.page), ...conditionKeys(taken)]) {
    if (here.has(key)) continue;
    const d = differenceIn(file, key);
    here.set(key, chosen(key) ?? (d ? sameDifference(cfg, d) || addDifference(cfg, d) || '' : key));
  }

  // Values that are not in the list yet come with their settings; those that are keep their own. On the pages
  // that choose their values themselves they do not show up.
  for (const key of here.keys()) {
    const to = here.get(key);
    if (!to || chosen(key) !== undefined) continue;
    const { alerts: rules = [], ...settings } = taken.find((v) => v.key === key) || {};
    let i = indexOfValue(cfg, to);
    if (i < 0) i = cfg.values.push({ ...settings, key: to, auto: false }) - 1;
    const v = cfg.values[i];
    for (const rule of rules) {
      const own = clone(rule);
      if (own.if) own.if.key = here.get(own.if.key);
      if (own.if && !own.if.key) continue;
      if ((v.alerts || []).length >= MAX_ALERTS || (v.alerts || []).some((a) => canonical(a) === canonical(own))) continue;
      v.alerts = [...(v.alerts || []), own];
    }
  }

  const page = clone(file.page);
  if (page.custom) {
    page.custom.items = page.custom.items.flatMap((it) => {
      if (it.type === 'picture') return files.has(it.file) ? [{ ...it, file: files.get(it.file) }] : [];
      if (it.type === 'map') return [renameInMap(it, (key) => here.get(key))];  // without one of them it says what is missing
      if (it.type !== 'value' && it.type !== 'graph') return [it];
      const next = { ...it, key: here.get(it.key) };
      if (!next.key) return [];
      if (it.helpKey) {
        next.helpKey = here.get(it.helpKey);
        if (!next.helpKey) delete next.helpKey;
      }
      if (it.parts) {
        next.parts = it.parts.map((p) => {
          const { key, ...rest } = p;
          return here.get(key) ? { ...rest, key: here.get(key) } : rest;
        });
      }
      return [next];
    });
    page.custom = normalizeCustom(page.custom, page.custom);
  } else {
    page.assign = page.assign.map((key) => here.get(key) || '');
  }
  const b = normalizeBackground(page.background);
  if (usesFile(b)) {
    const stored = storedBackground(files.has(b.file) ? { ...b, file: files.get(b.file) } : { ...b, type: 'theme', file: '' });
    if (stored) page.background = stored;
    else delete page.background;
  }
  // The colours and the look of the gauges it was made with, for this page only.
  if (canonical(file.theme) !== canonical(cleanTheme(themeOf(cfg)))) page.theme = { ...file.theme };
  if (canonical(file.gaugeLook) !== canonical(cleanLook(lookOf(cfg)))) page.gaugeLook = clone(file.gaugeLook);
  return cfg.pages.push(page) - 1;
}

/** The empty places for `count` pictures, given the ids that are taken; null when there are not enough. */
export function emptyPlaces(count, taken) {
  const free = BACKGROUND_FILES.filter((id) => !taken.has(id));
  return free.length >= count ? free.slice(0, count) : null;
}
