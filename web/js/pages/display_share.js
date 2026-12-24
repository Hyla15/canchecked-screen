// The Display tab's pages as files: one saved to give to someone else, and one from a file opened as a new
// page (profile/page_file.js). What is opened is a draft like any other edit: only its pictures are on the dashboard
// before Save, in empty places, and Discard takes them off again.

import { ApiError, api, download, upload } from '../api.js';
import { CUSTOM_ID } from '../model/custom_layout.js';
import { filesOf } from '../model/item_art.js';
import { alertSummary, conditionValues, parseKey, signalKey, valueDisplay } from '../model/screen.js';
import { loadSignals as loadProfileSignals } from '../model/signals.js';
import { MAX_PAGE_FILE_BYTES, emptyPlaces, makePageFile, openPage, pageFileName, planPage, readPageFile } from '../profile/page_file.js';
import { shownNumber } from '../profile/units.js';
import { shownUnit } from '../model/shown_unit.js';
import { fromCan } from '../model/own_values.js';
import { rulesOfPage } from '../model/page_rules.js';
import { field, fmtBytes, h, modal, pickFile, readFile, replace, saveFile, switchRow } from '../ui.js';

// Saves page `index` of the draft as a file. With its pictures that can take a while: `button` says so.
export async function savePage(ctx, index, button) {
  const { textContent } = button;
  button.disabled = true;
  button.textContent = 'Reading…';
  try {
    await makeFile(ctx, index);
  } finally {
    button.disabled = false;
    button.textContent = textContent;
  }
}

async function makeFile({ st, toast, screenInfo }, index) {
  const page = st.draft.pages[index];
  const pictures = new Map();
  let missing = 0;
  let keys = null;
  try {
    if (page.layout !== CUSTOM_ID) keys = (await api('POST', `/api/preview?page=${index}`, JSON.stringify(st.draft))).slots.map((s) => s.key || '');
    for (const id of filesOf(page.layout === CUSTOM_ID ? page : { background: page.background })) {
      try {
        pictures.set(id, new Uint8Array(await download(`/api/background/${id}`, { timeout: 60000 })));
      } catch (e) {
        if (!(e instanceof ApiError) || e.status !== 404) throw e;
        missing++;
      }
    }
  } catch (e) {
    toast(`The page was not saved as a file: ${e.message}`, 'bad', 6000);
    return;
  }
  const file = makePageFile({
    cfg: st.draft, index, keys, pictures, screen: screenInfo(), savedAt: new Date().toISOString(),
    nameOf: (key) => valueDisplay(key, st.draft, st.cat).label,
  });
  saveFile(pageFileName(index), JSON.stringify(file));
  toast(`Page ${index + 1} is saved as a file: its layout, designs, colours, pictures and the settings of its values. No Wi-Fi, passwords or other settings.${
    missing ? ` ${missing === 1 ? 'A picture that is' : `${missing} pictures that are`} not on the dashboard any more could not go along.` : ''}`, missing ? 'info' : 'ok', 7000);
}

// Asks for a file and adds its page to the draft. Resolves to { index, files }, the new page and the pictures
// that are on the dashboard for it, or null when nothing changed.
export async function openPageFile({ st, toast, screenInfo, taken }) {
  const picked = await pickFile('.json,application/json');
  if (!picked) return null;
  let file;
  let plan;
  let there;
  try {
    if (picked.size > MAX_PAGE_FILE_BYTES) throw new Error('This file is too large to be a page.');
    file = readPageFile(await readFile(picked, 'text'), { layouts: (st.layouts?.layouts || []).map((l) => l.id), screen: screenInfo() });
    st.signals ||= await loadProfileSignals(st.cat);
    there = file.pictures.size ? await api('GET', '/api/background') : { files: [], free: 0 };
    plan = planPage(file, st.draft, knownBy(st));
  } catch (e) {
    toast(e.message, 'bad', 8000);
    return null;
  }
  const life = { closed: false };
  const opened = await modal('Open this page?', null, (done) => question({ st, taken, life }, file, plan, there, done));
  life.closed = true;  // also with Escape or a tap beside it, while a picture is on its way
  return opened;
}

// The storage that `pictures` need: whole blocks of 4 KB, and the 64 KB that an upload must leave
// free (docs/web-api.md, PUT /api/background).
const BLOCK = 4096;
const KEEP_FREE = 64 * 1024;
const spaceFor = (pictures) => [...pictures.values()].reduce((sum, p) => sum + Math.ceil(p.bytes.length / BLOCK) * BLOCK, KEEP_FREE);

// Whether the active profile has the value `key` from the CAN bus.
function knownBy(st) {
  const signals = new Set((st.signals?.messages || []).flatMap((m) => (m.signals || []).map((s) => {
    const r = s.ref || { msg: m.id, ext: !!m.ext, signal: s.name };
    return signalKey(r.msg, r.ext, r.signal);
  })));
  return (key) => valueDisplay(key, st.draft, st.cat).available === true || (parseKey(key).kind === 'signal' && signals.has(key));
}

function question({ st, taken, life }, file, plan, there, done) {
  const d = st.draft;
  const choices = {};
  const alerts = new Set();
  let replaced = null;
  let busy = false;
  const size = [...file.pictures.values()].reduce((t, p) => t + p.bytes.length, 0);
  const placesIn = (list) => emptyPlaces(file.pictures.size, new Set([...list.files.map((f) => f.id), ...taken()]));
  const places = placesIn(there);
  const room = places && spaceFor(file.pictures) <= there.free;
  let without = false;

  const host = h('div', { class: 'stack' });
  const status = h('p', { class: 'small', role: 'status', hidden: true });
  const okBtn = h('button', { class: 'primary', onclick: open }, 'Open');
  const cancelBtn = h('button', { onclick: () => { if (!busy) done(null); } }, 'Cancel');
  const check = () => { okBtn.disabled = busy || (plan.full && replaced === null) || (file.pictures.size > 0 && !room && !without); };
  const say = (text, bad = false) => {
    status.hidden = !text;
    status.textContent = text;
    status.style.color = bad ? 'var(--danger)' : '';
  };

  const offered = conditionValues(d, st.cat).filter((v) => valueDisplay(v.key, d, st.cat).available !== false || !fromCan(v.key));
  function valueRow(v) {
    if (v.known && !v.noRoom) {
      return v.off ? h('p', { class: 'small warn-text' }, `${v.name} is switched off in your value list, so its place stays empty until you turn it on.`) : null;
    }
    const sel = h('select', {
      onchange: () => {
        if (sel.value === 'keep') delete choices[v.key];
        else choices[v.key] = sel.value === 'none' ? '' : sel.value;
        render();
      },
    }, v.noRoom ? null : h('option', { value: 'keep', selected: !(v.key in choices) }, 'Show "--"'),
    h('option', { value: 'none', selected: v.noRoom ? !choices[v.key] : choices[v.key] === '' }, 'Leave its place empty'),
    offered.map((o) => h('option', { value: o.key, selected: choices[v.key] === o.key }, o.label)));
    return field(`${v.name}: ${v.noRoom ? 'all 8 differences are in use, so it cannot be added' : 'not in your profile'}`, sel);
  }

  // A limit of the file as this dashboard writes it. Its differences are those of the file: "diff1" is another one here.
  const inFile = { ...d, differences: file.differences, values: file.values };
  const limitText = (key, n) => `${Number(shownNumber(shownUnit(key, inFile), n).toFixed(2))} ${valueDisplay(key, inFile, st.cat).unit}`.trim();

  function alertRow(a) {
    const name = file.names[a.key];
    const what = alertSummary([a.alert], (key) => file.names[key] || key, (n, key = a.key) => limitText(key, n));
    if (a.noRoom) return h('p', { class: 'small muted' }, `${name} ${what}: your ${name} has as many alerts as it can have.`);
    return switchRow(`${name} ${what}`, alerts.has(a.id), (on) => { if (on) alerts.add(a.id); else alerts.delete(a.id); },
      a.listed ? 'Added to the alerts you have for it' : null);
  }

  function render() {
    const kept = plan.values.filter((v) => v.listed && !(v.key in choices)).map((v) => v.name);
    const own = new Set(plan.values.filter((v) => !v.noRoom && !(v.key in choices)).map((v) => v.key));
    const offeredAlerts = plan.alerts.filter((a) => own.has(a.key));  // not for a place with another value, or none
    const rows = plan.values.map(valueRow).filter(Boolean);
    const goes = h('select', { 'aria-label': 'The page that goes', onchange: () => { replaced = goes.value === '' ? null : Number(goes.value); render(); } },
      h('option', { value: '', selected: replaced === null }, 'Choose a page…'),
      d.pages.map((_, i) => h('option', { value: String(i), selected: replaced === i }, `Page ${i + 1}${i === d.activePage ? ' (on screen)' : ''}`)));
    const rules = replaced === null ? [] : rulesOfPage(d, replaced);
    replace(host,
      h('p', { class: 'muted' }, 'It is added as a new page. Your own pages, pictures and the settings of your values stay as they are, and nothing is final until you save.'),
      plan.full ? field('All 8 pages are in use. Which one may go?', goes) : null,
      rules.length ? h('p', { class: 'small warn-text' }, `Rule ${rules.join(', ')} shows that page by itself and goes too.`) : null,
      rows.length ? h('div', { class: 'stack' }, h('h3', null, 'Values'), rows) : null,
      kept.length ? h('p', { class: 'small muted' }, `With your own settings, as they are in your value list already: ${kept.join(', ')}.`) : null,
      offeredAlerts.length ? h('div', { class: 'stack' }, h('h3', null, 'Alerts'),
        h('p', { class: 'small warn-text' }, 'Limits differ per engine. Only turn on what is right for yours.'), offeredAlerts.map(alertRow)) : null,
      file.pictures.size ? h('p', { class: 'small muted' }, `${file.pictures.size === 1 ? 'One picture' : `${file.pictures.size} pictures`}, ${fmtBytes(size)}.`) : null,
      file.pictures.size && !room ? switchRow('Open it without the pictures', without, (on) => { without = on; check(); },
        places ? `They do not fit: there is ${fmtBytes(there.free)} free on the dashboard, and 64 KB of that must stay free. Remove a picture or GIF under Background and colours to make room.`
          : 'All 32 places for pictures are in use. Remove a picture or GIF under Background and colours to make room.') : null);
    check();
  }

  async function open() {
    busy = true;
    check();
    cancelBtn.disabled = true;
    const files = new Map();
    try {
      if (file.pictures.size && room) {
        // Asked again: another phone may have put a picture there while this was open.
        const free = placesIn(await api('GET', '/api/background'));
        if (!free) throw new Error('All places for pictures are in use now.');
        for (const [i, [id, p]] of [...file.pictures].entries()) {
          const to = free[i];
          files.set(id, to);
          const which = file.pictures.size > 1 ? `Picture ${i + 1} of ${file.pictures.size}` : 'The picture';
          await upload(`/api/background/${to}`, new Blob([p.bytes]), (share) => say(`${which} goes to the dashboard… ${Math.round(share * 100)} %`), { method: 'PUT' });
        }
      }
    } catch (e) {
      await removePictures([...files.values()]);
      busy = false;
      okBtn.hidden = true;
      cancelBtn.disabled = false;
      say(`The page was not added: a picture could not be stored. ${e.message}`, true);
      replace(host, h('p', { class: 'muted' }, 'Close this and open the file again when there is room, or when the dashboard is in reach.'));
      return;
    }
    // The settings as they are now: they are read again when they were changed elsewhere.
    const index = life.closed ? -1 : openPage(st.draft, file, { choices: allChoices(), alerts: [...alerts], files, replace: replaced });
    if (index < 0) await removePictures([...files.values()]);
    if (!life.closed) done(index < 0 ? null : { index, files: [...files.values()] });
  }

  // A difference without room that nobody chose something for: its place stays empty.
  const allChoices = () => ({ ...Object.fromEntries(plan.values.filter((v) => v.noRoom).map((v) => [v.key, ''])), ...choices });

  render();
  return {
    body: [host, status, h('div', { class: 'row' }, cancelBtn, okBtn)],
    focus: () => okBtn.focus(),
  };
}

// Takes pictures off the dashboard that came with a page that is not kept. One that does not go is only in the way.
export async function removePictures(ids) {
  for (const id of ids) await api('DELETE', `/api/background/${id}`).catch(() => null);
}
