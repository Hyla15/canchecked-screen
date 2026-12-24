// Profiles: the ECU profiles on the dashboard (switch, rename, export, delete), a new profile
// from a DBC file (mapped automatically, then active at once), a new version of a DBC that
// keeps the mapping and corrections, importing an exported profile, putting a built-in
// profile back, and the Advanced settings of the active profile (pages/profile_advanced.js).

import { api, screenToChange } from '../api.js';
import { idText } from '../dbc/can_id.js';
import { lineList } from '../dbc/parser.js';
import { usedKeys } from '../model/own_values.js';
import { draftWithValues } from '../model/screen.js';
import { summarize } from '../profile/automap.js';
import { toJsonText } from '../profile/build.js';
import { channelById } from '../profile/channels.js';
import {
  activateProfile, addBuiltinProfile, deleteProfile, exportOf, listProfiles, liveFrames, loadedLines, readJsonFile, storeProfile,
} from '../profile/device.js';
import {
  checkName, cleanVersion, emptySignals, exportedFiles, exportFileName, makeId, makeProfileJson, nameFromFile, newProfileFiles, nowIso,
  readDbc, readExport, uniqueName, VALID_ID,
} from '../profile/files.js';
import { emptyMapping, mappedChannels, updateMapping } from '../profile/mapping.js';
import { DISPLAY_DRAFT, loadDraft, saveDraft } from '../store.js';
import { ask, askText, fmtBytes, fmtValue, h, pickFile, readFile, replace, rowButton, saveFile } from '../ui.js';
import { createAdvanced } from './profile_advanced.js';
import { channelTitle, signalChoice } from './signal_choice.js';

let advancedNow = null;
let mounted = null;  // the tab that is open: { take(result), openAdvanced(), use(profile) }
let left = null;     // the result of what ended while another tab was open: for when this one opens again

export function isDirty() {
  return !!advancedNow && advancedNow.isDirty();
}

export async function canLeave() {
  if (!isDirty()) return true;
  return ask({
    title: 'Leave without saving?',
    body: advancedNow.hasForm() ? 'The signal that you are filling in under Advanced is not kept.'
      : 'Your changes in Advanced are kept in this browser tab, but the dashboard does not use them until you save.',
    ok: 'Leave', cancel: 'Stay',
  });
}

export async function mount(view, ctx) {
  const { catalog, live, toast } = ctx;
  const st = {
    list: null,       // GET /api/profiles
    open: null,       // id of the profile whose actions are shown
    busy: '',         // what is going on (an upload); buttons are off meanwhile
    result: null,     // what the last action did: { title, kind, lines, lists (null: left out), actions }, and
                      // for the active profile (`of`: its id) `doubts`: what the automatic mapping leaves to the user
  };

  let gone = false;   // another tab is open: what still goes on here changes nothing of what is there by then

  const busyHost = h('div');
  const resultHost = h('div');
  const listHost = h('section', { class: 'card' });
  const addHost = h('section', { class: 'card' });
  const advHost = h('details', { class: 'card' });
  replace(view, busyHost, resultHost, listHost, addHost, advHost);

  const advanced = createAdvanced(advHost, ctx, {
    onSaved: async (mapping) => {
      await showChosen(mapping);
      await refreshList();
    },
    onChange: () => { if (st.result?.doubts) renderResult(); },
  });
  advancedNow = advanced;

  // ---- helpers -----------------------------------------------------------------------

  async function refreshList() {
    st.list = await listProfiles();
    if (gone) return;
    // Another phone chose another profile: the answers would go to that one.
    if (st.result?.doubts?.length && st.result.of !== st.list.active) st.result = { ...st.result, doubts: [] };
    renderAll();
    advanced.setProfile(st.list.profiles.find((p) => p.active) || null);
  }

  async function run(label, fn) {
    if (st.busy) return;
    const { result } = st;
    st.busy = label;
    renderAll();
    try {
      await fn((text) => { st.busy = text; renderBusy(); });
    } catch (e) {
      toast(e.message || String(e), 'bad', 8000);
    } finally {
      st.busy = '';
      renderAll();
      if (gone && st.result !== result && st.result) {
        toast(`${st.result.title}. More about it is on the Profiles tab.`, st.result.doubts?.length ? 'info' : 'ok', 9000);
        if (mounted) mounted.take(st.result);
        else left = st.result;
        return;
      }
      // The result is at the top of the page, and the button that led to it is not.
      if (st.result !== result && st.result?.doubts?.length) resultHost.querySelector('.result').scrollIntoView({ behavior: 'smooth' });
    }
  }

  // The catalog again after the active profile changed. Without an answer the next page asks.
  const freshCatalog = () => catalog.get(true).catch(() => null);

  const ids = () => st.list.profiles.map((p) => p.id);
  // Asked again right before a profile is made: another phone may have made one since the list was drawn, and a profile that
  // gets the id of another one replaces it.
  async function idsNow() {
    st.list = await listProfiles();
    return ids();
  }
  const names = () => st.list.profiles.map((p) => p.name);

  // Channels a new profile shows that the screen's value list lacks: added, so pages that
  // fill themselves show them. Returns what to say about it, as a list of lines.
  async function addToScreen(channels) {
    try {
      const { config } = await screenToChange();
      const have = new Set(config.values.map((v) => v.key));
      const add = channels.filter((ch) => ch !== 'protection_flags' && !have.has(ch));
      if (!add.length) return [];
      config.values.push(...add.map((key) => ({ key })));
      await api('PUT', '/api/screen', JSON.stringify(config));
      // Unsaved changes on the Display tab get them too: this is no change of somebody else.
      if (loadDraft(DISPLAY_DRAFT)) {
        const draft = draftWithValues(loadDraft(DISPLAY_DRAFT), (await api('GET', '/api/screen')).config, add);
        if (draft) saveDraft(DISPLAY_DRAFT, draft);
      }
      return [`Added to the screen's value list: ${add.map((c) => channelById(c).label).join(', ')}.`];
    } catch (e) {
      return [];  // the value list stays as it was
    }
  }

  // The signals that were chosen for a new profile are saved: the screen gets their channels too.
  async function showChosen(mapping) {
    const { result } = st;
    if (!result?.doubts) return;
    const mapped = new Set(mappedChannels(mapping));
    result.lines.push(...await addToScreen(result.doubts.map((d) => d.channel).filter((ch) => mapped.has(ch))));
  }

  // The lines of a DBC that were left out, as a sentence; '' when there are none.
  function skippedText({ skipped }) {
    if (!skipped.length) return '';
    return skipped.length === 1
      ? `Line ${skipped[0]} could not be read and is skipped.`
      : `${skipped.length} lines could not be read and are skipped: ${lineList(skipped)}.`;
  }

  // What reading the file noted, as a list of a result; null without notes.
  function fileNotes(warnings) {
    return warnings.length ? { title: `Notes on the file (${warnings.length})`, items: warnings.map((w) => h('li', null, w)) } : null;
  }

  // Asks before an action that drops the changes in Advanced.
  function askToDiscard(why) {
    return ask({ title: 'Discard your changes in Advanced?', body: why, ok: 'Discard', danger: true });
  }

  // ---- actions -----------------------------------------------------------------------

  // A DBC file chosen on the phone and read: { file, bytes, parsed }, or null (none chosen, or
  // it could not be read: then the page says why).
  async function pickDbc() {
    const file = await pickFile('.dbc,.DBC');
    if (!file) return null;
    try {
      const bytes = new Uint8Array(await readFile(file));
      return { file, bytes, parsed: readDbc(bytes) };
    } catch (e) {
      toast(e.message, 'bad', 7000);
      return null;
    }
  }

  // The same, before the dashboard switches to another profile.
  const askToSwitch = () => askToDiscard('They belong to the profile that is active now.');

  async function newFromDbc() {
    if (isDirty() && !(await askToSwitch())) return;
    const dbc = await pickDbc();
    if (!dbc) return;
    const { file, bytes, parsed } = dbc;
    const count = parsed.signals.messages.reduce((n, m) => n + m.signals.length, 0);
    const name = await askText({
      title: 'New profile', label: 'Name', value: uniqueName(nameFromFile(file.name), names()), ok: 'Make the profile',
      hint: [`${file.name}: ${count} signals in ${parsed.signals.messages.length} messages.`, skippedText(parsed.dbc), 'The dashboard switches to the new profile.'].filter(Boolean).join(' '),
      check: checkName,
    });
    if (name === null) return;
    await run('Looking at the CAN bus…', async (progress) => {
      const frames = await liveFrames();
      progress('Mapping the signals…');
      const { id, auto, mapping, files } = await newProfileFiles({ name, fileName: file.name, bytes, parsed, frames, taken: await idsNow() });
      const res = await storeProfile(id, files, { activate: true, onProgress: progress });
      if (!gone) advanced.discard();
      const added = await addToScreen(mappedChannels(mapping));
      await freshCatalog();
      st.result = { ...newProfileResult(name, auto, parsed, [...added, ...loadedLines(res)]), of: id };
      await refreshList();
    });
  }

  function newProfileResult(name, auto, parsed, more) {
    const sum = summarize(auto);
    const lines = [`${sum.headline}.`, skippedText(parsed.dbc)].filter(Boolean);
    if (sum.namesOnly) lines.push(auto.busMismatch ? sum.namesOnly : `${sum.namesOnly} Check the values on the Live tab with the ignition on.`);
    lines.push(...more);
    const mappedRows = auto.found.map((f) => {
      const ch = channelById(f.channel);
      return h('li', null,
        h('b', null, ch.label), ` ← ${f.signal} `, h('span', { class: 'muted' }, `(${f.msgName}, ${idText(f.msg, f.ext)})`),
        f.convert ? h('span', { class: 'badge' }, `from ${f.convert.from}`) : null,
        f.value !== null ? h('span', { class: 'muted' }, ` now ${fmtValue(f.value, ch.decimals)}${ch.unit ? ` ${ch.unit}` : ''}`) : null,
        f.plausible === false ? h('span', { class: 'badge warn' }, 'unlikely value') : null);
    });
    const lists = [mappedRows.length ? { title: 'Channels', items: mappedRows, open: true } : null];
    if (auto.notReceived.length) {
      lists.push({
        title: 'Not on the bus now',
        note: 'These have a signal in the DBC, but its message was not received. Turn it on in the ECU, then use "Map all channels again" under Advanced.',
        items: auto.notReceived.map((n) => h('li', null, h('b', null, channelById(n.channel).label), ` ← ${n.signal} `,
          h('span', { class: 'muted' }, `(${n.msgName}, ${idText(n.msg, n.ext)})`))),
        open: true,
      });
    }
    if (auto.rejected.length) {
      lists.push({
        title: `Skipped (${auto.rejected.length})`,
        items: auto.rejected.map((r) => h('li', null, `${channelById(r.channel).label}: ${r.signal} (${r.msgName}): ${r.reason}`)),
      });
    }
    lists.push(fileNotes(parsed.warnings));
    return {
      title: `"${name}" is active`, kind: auto.found.length && !auto.busMismatch && !auto.doubts.length ? 'ok' : 'warn', lines, lists, doubts: auto.doubts,
      actions: [
        { label: 'Live values', onclick: () => ctx.navigate('live') },
        { label: 'Advanced', onclick: () => mounted?.openAdvanced() },
      ],
    };
  }

  async function newVersion(p) {
    if (p.active && isDirty() && !(await askToDiscard('A new DBC replaces the mapping you are editing.'))) return;
    const dbc = await pickDbc();
    if (!dbc) return;
    const { file, bytes, parsed } = dbc;
    await run(`Reading "${p.name}"…`, async (progress) => {
      const [profile, oldMapping, oldSignals] = await Promise.all([
        readJsonFile(p.id, 'profile.json'), readJsonFile(p.id, 'mapping.json'), readJsonFile(p.id, 'signals.json'),
      ]);
      let screenKeys = [];
      let frames = [];
      if (p.active) {
        screenKeys = await api('GET', '/api/screen').then((s) => usedKeys(s.config)).catch(() => []);
        frames = await liveFrames();
      }
      const { mapping, changes, doubts } = updateMapping(oldMapping, parsed.signals, { oldSignals, frames, screenKeys });
      const updated = await makeProfileJson({
        id: p.id, name: profile.name, source: { fileName: file.name, bytes, version: parsed.dbc.version },
        can: profile.can, createdAt: profile.createdAt || nowIso(), updatedAt: nowIso(),
      });
      const res = await storeProfile(p.id, {
        'source.dbc': bytes, 'signals.json': parsed.signals, 'mapping.json': mapping, 'profile.json': updated,
      }, { onProgress: progress });
      if (p.active) {
        if (!gone) advanced.reload();
        await freshCatalog();
      }
      const serious = changes.filter((c) => c.kind !== 'new');
      const labels = doubts.map((d) => channelById(d.channel).label).join(', ');
      st.result = {
        title: `"${profile.name}" has the new DBC`, kind: serious.length || doubts.length ? 'warn' : 'ok',
        doubts: p.active ? doubts : [],
        of: p.id,
        lines: [
          changes.length ? `${changes.length} thing${changes.length === 1 ? '' : 's'} to know:` : 'Every signal the profile uses is the same as before. Your mapping and corrections are kept.',
          skippedText(parsed.dbc),
          doubts.length && !p.active ? `Not certain, so not shown: ${labels}. Choose their signals under Advanced once the dashboard uses this profile.` : '',
          ...loadedLines(res),
        ].filter(Boolean),
        lists: [
          changes.length ? { items: changes.map((c) => h('li', null, c.text)), open: true } : null,
          fileNotes(parsed.warnings),
        ],
        actions: [],
      };
      await refreshList();
    });
  }

  async function newWithoutDbc() {
    if (isDirty() && !(await askToSwitch())) return;
    const name = await askText({
      title: 'Profile without a DBC', label: 'Name', value: uniqueName('My ECU', names()), ok: 'Make the profile',
      hint: 'For an ECU without a DBC file: you add its signals yourself under Advanced. The dashboard switches to this profile.',
      check: checkName,
    });
    if (name === null) return;
    await run('Making the profile…', async (progress) => {
      const id = makeId(name, await idsNow());
      const profile = await makeProfileJson({ id, name, createdAt: nowIso() });
      const res = await storeProfile(id, {
        'signals.json': emptySignals(), 'mapping.json': emptyMapping(), 'profile.json': profile,
      }, { activate: true, onProgress: progress });
      if (!gone) advanced.discard();
      await freshCatalog();
      st.result = {
        title: `"${name}" is active`, kind: 'ok',
        lines: ['It has no signals yet. Add them under Advanced (Your own signals), then choose them for the channels.', ...loadedLines(res)],
        lists: [], actions: [],
      };
      await refreshList();
      advHost.open = true;
    });
  }

  async function importProfile() {
    const file = await pickFile('.json,application/json');
    if (!file) return;
    let data;
    try {
      data = readExport(await readFile(file, 'text'));
    } catch (e) {
      toast(e.message, 'bad', 7000);
      return;
    }
    await run('Importing…', async (progress) => {
      const p = data.profile;
      const taken = await idsNow();
      const id = VALID_ID.test(p.id) && !taken.includes(p.id) ? p.id : makeId(p.name, taken);
      let name = String(p.name).trim() || id;
      if (checkName(name)) name = id;
      name = uniqueName(name, names());
      const res = await storeProfile(id, exportedFiles(data, { id, name, updatedAt: nowIso() }), { onProgress: progress });
      st.result = {
        title: `Imported "${name}"`, kind: 'ok',
        lines: [
          name !== p.name ? `A profile named "${p.name}" was here already, so this one is called "${name}".` : 'The dashboard keeps using the profile it has now.',
          ...((res && res.warnings) || []),
        ],
        lists: [fileNotes(data.warnings)],
        actions: [{ label: 'Use this profile', primary: true, onclick: () => mounted?.use({ id, name }) }],
      };
      await refreshList();
    });
  }

  async function use(p) {
    if (isDirty() && !(await askToSwitch())) return;
    await run(`Switching to "${p.name}"…`, async () => {
      const res = await activateProfile(p.id);
      if (!gone) advanced.discard();
      await freshCatalog();
      st.result = null;
      const notes = loadedLines(res);
      toast(notes.length ? `The dashboard uses "${p.name}" now. ${notes.join(' ')}` : `The dashboard uses "${p.name}" now.`, notes.length ? 'info' : 'ok', notes.length ? 8000 : 3500);
      await refreshList();
    });
  }

  async function rename(p) {
    const name = await askText({
      title: 'Rename', label: 'Name', value: p.name, ok: 'Rename',
      check: (t) => checkName(t) || (t.trim() !== p.name && names().includes(t.trim()) ? 'Another profile has this name.' : ''),
    });
    if (name === null || name === p.name) return;
    await run('Renaming…', async (progress) => {
      const profile = await readJsonFile(p.id, 'profile.json');
      await storeProfile(p.id, { 'profile.json': { ...profile, name, updatedAt: nowIso() } }, { onProgress: progress });
      if (p.active) await freshCatalog();
      await refreshList();
    });
  }

  async function exportProfile(p) {
    await run('Fetching the profile…', async () => {
      const doc = await exportOf(p.id);
      saveFile(exportFileName(doc.profile), toJsonText(doc));
      toast('Saved as a file. Import it on this page to get the profile back, on this dashboard or another one.', 'ok', 5000);
    });
  }

  const builtinOf = (id) => (st.list.builtins || []).find((b) => b.id === id) || null;

  async function remove(p) {
    const again = builtinOf(p.id) ? ' The built-in version can be added again under "Add a profile", without your corrections.' : '';
    const ok = await ask({
      title: `Delete "${p.name}"?`,
      body: `Its DBC, mapping and corrections are removed from the dashboard. This cannot be undone; export the profile first to keep a copy.${again}`,
      ok: 'Delete', danger: true,
    });
    if (!ok) return;
    await run('Deleting…', async () => {
      await deleteProfile(p.id);
      st.open = null;
      toast(`"${p.name}" is deleted.`, 'ok');
      await refreshList();
    });
  }

  async function addBuiltin(b) {
    await run(`Adding "${b.name}"…`, async () => {
      const res = await addBuiltinProfile(b.id);
      st.result = {
        title: `"${b.name}" is in the list`, kind: 'ok',
        lines: ['The built-in profile is back, as the firmware has it. The dashboard keeps using the profile it has now.', ...loadedLines(res)],
        lists: [],
        actions: [{ label: 'Use this profile', primary: true, onclick: () => mounted?.use(b) }],
      };
      await refreshList();
    });
  }

  // ---- drawing -----------------------------------------------------------------------

  function renderBusy() {
    replace(busyHost, st.busy ? h('div', { class: 'banner banner-info', role: 'status' }, st.busy) : null);
  }

  function answer(...choice) {
    const choose = () => advanced.choose(...choice);
    return advanced.mapping() ? choose() : run('Reading the profile…', choose);
  }

  // The questions that the automatic mapping has. A choice is a change in Advanced, with the same Save.
  function renderDoubts(doubts) {
    const mapping = advanced.mapping();
    const open = doubts.filter((d) => mapping?.channels[d.channel] === undefined).length;
    return h('section', { class: 'doubts' },
      h('h3', null, open ? `Choose yourself (${open})` : 'Chosen by you'),
      h('p', { class: 'small muted' }, 'The file does not make clear which signal these are. A wrong one would put a wrong value on your screen, so the page does not guess. Choose what is right, then press Save. Not sure? Leave it open: it is not shown then, and you can still choose later under Advanced.'),
      h('div', { class: 'list' }, doubts.map((d) => h('div', { class: 'item' },
        h('div', { class: 'title' }, channelTitle(channelById(d.channel))),
        signalChoice(d, mapping, (candidate, unit) => answer(d, candidate, unit), { disabled: !!st.busy })))));
  }

  function renderResult() {
    const r = st.result;
    if (!r) {
      replace(resultHost);
      return;
    }
    replace(resultHost, h('section', { class: `card result ${r.kind || ''}` },
      h('h2', null, r.title),
      r.lines.map((t) => h('p', null, t)),
      r.doubts?.length ? renderDoubts(r.doubts) : null,
      r.lists.filter(Boolean).map((l) => (l.title
        ? h('details', { open: !!l.open }, h('summary', null, l.title), l.note ? h('p', { class: 'small muted' }, l.note) : null, h('ul', { class: 'facts' }, l.items))
        : h('ul', { class: 'facts' }, l.items))),
      h('div', { class: 'row end' },
        r.actions.map((a) => h('button', { class: a.primary ? 'primary' : '', disabled: !!st.busy, onclick: a.onclick }, a.label)),
        h('button', { onclick: () => { st.result = null; renderResult(); } }, 'Close'))));
  }

  function profileSub(p) {
    const parts = [];
    if (p.problem) parts.push(p.problem);  // a sentence: "Its profile.json is missing."
    else if (p.hasDbc) parts.push([p.fileName, cleanVersion(p.version) ? `version ${cleanVersion(p.version)}` : '', fmtBytes(p.size)].filter(Boolean).join(' · '));
    else parts.push('No DBC: own signals only');
    if (p.updatedAt) parts.push(`changed ${p.updatedAt.slice(0, 10)}`);
    parts.push(p.autoBitrate ? 'CAN speed: auto' : `CAN ${p.bitrate / 1000} kbit/s`);
    return parts.join(' · ');
  }

  function renderList() {
    const l = st.list;
    const off = !!st.busy;
    const items = l.profiles.map((p) => {
      const isOpen = st.open === p.id;
      return h('div', { class: 'item' },
        h('div', { class: 'row' },
          rowButton(isOpen, () => { st.open = isOpen ? null : p.id; renderList(); },
            h('div', { class: 'title' }, p.name,
              p.active ? h('span', { class: 'badge on' }, 'active') : null,
              p.problem ? h('span', { class: 'badge warn' }, 'damaged') : null),
            h('div', { class: 'sub' }, profileSub(p)))),
        isOpen ? h('div', { class: 'edit row' },
          p.active ? null : h('button', { class: 'primary small', disabled: off, onclick: () => use(p) }, 'Use this profile'),
          h('button', { class: 'small', disabled: off, onclick: () => newVersion(p) }, p.hasDbc ? 'New version of the DBC…' : 'Add a DBC…'),
          h('button', { class: 'small', disabled: off, onclick: () => rename(p) }, 'Rename'),
          h('button', { class: 'small', disabled: off, onclick: () => exportProfile(p) }, 'Export'),
          p.active ? null : h('button', { class: 'danger small', disabled: off, onclick: () => remove(p) }, 'Delete')) : null);
    });
    replace(listHost,
      h('h2', null, 'Profiles'),
      h('p', { class: 'small muted' }, 'A profile tells the dashboard what the CAN messages of an ECU mean: its DBC file, which signal is RPM, coolant temperature and so on, and your corrections. Tap a profile for what you can do with it.'),
      h('div', { class: 'list' }, items),
      h('p', { class: 'small muted', style: { marginTop: '10px' } }, `Storage: ${fmtBytes(l.fsUsed)} of ${fmtBytes(l.fsTotal)} used.`));
  }

  function renderAdd() {
    const off = !!st.busy;
    const missing = ((st.list && st.list.builtins) || []).filter((b) => !b.installed);
    replace(addHost,
      h('h2', null, 'Add a profile'),
      h('p', { class: 'small muted' }, 'Choose the DBC file of your ECU. The page finds the signals for RPM, temperatures, pressures and the like, and the dashboard switches to the new profile. With the ignition on, it also checks which messages are really on the bus.'),
      h('div', { class: 'row' },
        h('button', { class: 'primary', disabled: off, onclick: newFromDbc }, 'Upload a DBC file'),
        h('button', { disabled: off, onclick: importProfile }, 'Import a profile file'),
        h('button', { class: 'ghost', disabled: off, onclick: newWithoutDbc }, 'Start without a DBC')),
      missing.length ? h('p', { class: 'small muted', style: { marginTop: '12px' } }, 'Built-in profiles that are not in the list:') : null,
      missing.length ? h('div', { class: 'row' }, missing.map((b) => h('button', { class: 'small', disabled: off, onclick: () => addBuiltin(b) }, `Add ${b.name}`))) : null);
  }

  function renderAll() {
    renderBusy();
    renderResult();
    if (st.list) renderList();
    renderAdd();
    advanced.setBusy(!!st.busy);
  }

  // ---- start -------------------------------------------------------------------------

  replace(listHost, h('p', { class: 'muted' }, 'Loading the profiles…'));
  const me = {
    take(result) {
      st.result = result;
      refreshList().catch(() => renderResult());
    },
    openAdvanced() {
      advHost.open = true;
      advHost.scrollIntoView({ behavior: 'smooth' });
    },
    use,
  };
  mounted = me;
  st.result = left;
  left = null;

  // Another phone, or something that went on after this tab was left, changed the profile in use. Not while a signal is being
  // filled in: that form would be gone.
  let pg = null;
  let following = false;
  const off = live.on((msg) => {
    if (msg.t !== 'live' || msg.pg === pg) return;
    if (pg === null) pg = msg.pg;
    if (msg.pg === pg || !st.list || st.busy || following || advanced.hasForm()) return;
    following = true;
    const was = st.list.profiles.find((p) => p.active);
    const unsaved = isDirty();
    refreshList().then(() => {
      pg = msg.pg;
      if (!gone && unsaved && was && st.list.active !== was.id) {
        toast(`The dashboard uses another profile now. Your changes to "${was.name}" are not saved; they come back here when it uses that one again.`, 'info', 10000);
      }
    }).catch(() => {}).finally(() => { following = false; });
  });

  const leave = () => {
    gone = true;
    off();
    advanced.destroy();
    if (mounted === me) mounted = null;  // another one can be open by now
    if (advancedNow === advanced) advancedNow = null;
  };
  try {
    await refreshList();
  } catch (e) {
    leave();
    throw e;
  }
  return leave;
}
