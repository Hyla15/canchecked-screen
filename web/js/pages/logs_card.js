// The Logs tab's list of logs (GET /api/logs): recording one, setting a mark, keeping an automatic one, downloading and
// removing, and what goes first when there is no room.

import { api, download } from '../api.js';
import { LOG_KINDS, MAX_LOG_BYTES, readLog } from '../model/log_file.js';
import { logOf } from '../model/log_settings.js';
import { asLogged, logCsv } from '../model/log_use.js';
import { clockText, logFileName, logTitle } from '../model/log_view.js';
import { ask, fmtBytes, h, modal, pickFile, readFile, replace, saveFile } from '../ui.js';

const EVERY_MS = 3000;
const KIND_NAMES = { automatic: 'Automatic', recorded: 'Recorded', saved: 'Saved' };
export const LOG_FILE_TYPE = '.mxlog';

/** Asks in which form a log is wanted, and gives it to the browser. `log`: read already, or `bytes()` gets the file. */
export async function saveLogAs({ name, bytes, showOf, toast }) {
  const choice = await modal('Download this log', null, (done) => {
    const pick = (what, title, about) => h('button', { class: 'choice', onclick: () => done(what) }, h('b', null, title), h('span', { class: 'small muted' }, about));
    const first = pick('file', 'The log itself', 'To open it here again later, or to give to someone else. Small.');
    return {
      body: [first,
        pick('csv', 'CSV', 'A table for a spreadsheet, with a line for each sample.'),
        h('div', { class: 'row' }, h('button', { onclick: () => done(null) }, 'Cancel'))],
      focus: () => first.focus(),
    };
  });
  if (!choice) return;
  try {
    const data = await bytes();
    if (choice === 'file') {
      saveFile(`${name}${LOG_FILE_TYPE}`, data, 'application/octet-stream');
      return;
    }
    saveFile(`${name}.csv`, new Blob(logCsv(readLog(data), { showOf })), 'text/csv');
  } catch (e) {
    toast(e.message, 'bad', 6000);
  }
}

// A log is at most a few MB, and the Wi-Fi in a car is slow.
const logBytes = async (id) => new Uint8Array(await download(`/api/logs/${id}`, { as: 'bytes', timeout: 180000 }));

/** `open(log, { name, title, bytes, id })`: shows a log that was read; `id`: it is one of the dashboard. `showOf(value)`: how the page shows a value of a log. */
export function createLogsCard({ toast, open, showOf = () => asLogged }) {
  const el = h('section', { class: 'card' });
  let screen = null;
  let logs = null;
  let drawn = '';
  let busy = '';  // the log that is being read, and what for: "view 4", "get 4"
  const again = new Map();  // what was asked -> when it may be asked again
  const sizes = new Map();  // id -> the element with how long and how large it is
  let roomBox = null;

  const settings = () => logOf(screen);

  async function refresh() {
    try {
      logs = await api('GET', '/api/logs');
    } catch (e) {
      return;  // the bar at the top says that there is no connection
    }
    render();
  }

  // The second of two quick taps does nothing: it would ask for the same once more, or the button does the opposite by then.
  async function change(method, path, said, what = path) {
    if (Date.now() < (again.get(what) ?? 0)) return;
    again.set(what, Infinity);
    try {
      await api(method, path);
      if (said) toast(said, 'ok');
    } catch (e) {
      toast(e.message, 'bad');
    }
    await refresh();
    again.set(what, Date.now() + 700);  // from when the button is the new one
  }

  async function show(bytes, about) {
    let log;
    try {
      log = readLog(bytes);
    } catch (e) {
      toast(e.message, 'bad', 7000);
      return;
    }
    if (!log.times.length) toast('There is nothing in this log yet.', 'info');
    else open(log, about(log));
  }

  // The file of a log, while the button that asked for it says so.
  async function read(l, what) {
    if (busy) throw new Error('Another log is still being read.');
    busy = `${what} ${l.id}`;
    draw();
    try {
      return await logBytes(l.id);
    } finally {
      busy = '';
      if (el.isConnected) draw();
    }
  }

  async function view(l) {
    try {
      const bytes = await read(l, 'view');
      await show(bytes, () => ({ id: l.id, bytes, name: logFileName(l), title: logTitle(l) }));
    } catch (e) {
      toast(e.message, 'bad');
    }
  }

  const record = (stop) => change('POST', `/api/logs/${stop ? 'stop' : 'start'}`, stop ? 'Recording stopped.' : 'Recording started.', 'record');

  async function openFile() {
    const file = await pickFile('');
    if (!file) return;
    if (file.size > MAX_LOG_BYTES) {
      toast('This file is too large to be a log.', 'bad');
      return;
    }
    let bytes;
    try {
      bytes = new Uint8Array(await readFile(file));
    } catch (e) {
      toast(e.message, 'bad', 8000);
      return;
    }
    await show(bytes, () => ({ bytes, name: file.name.replace(/\.[^.]*$/, ''), title: file.name }));
  }

  async function remove(l) {
    const ok = await ask({
      title: `Remove ${logTitle(l)}?`,
      body: `${KIND_NAMES[l.kind]} log ${l.id}, ${clockText(l.to - l.from)} long. This cannot be undone.${l.recording ? ' It is being recorded now: that stops.' : ''}`,
      ok: 'Remove', danger: true,
    });
    if (ok) await change('DELETE', `/api/logs/${l.id}`, 'Removed.');
  }

  function recorder() {
    const on = logs.recording;
    const say = logs.off ? 'Logs do not work now: the storage does not open, or the dashboard is in safe mode.'
      : (on ? (logs.running ? 'Recording. The screen shows a red dot.' : 'Recording starts as soon as the ECU sends something.')
        : (logs.running && settings().auto ? `The last ${settings().minutes} minutes are kept by themselves. Record what you want to have longer.`
          : (settings().auto ? 'The dashboard logs by itself as soon as the ECU sends something.' : 'Nothing is logged now.')));
    return [
      h('p', { class: `small ${logs.full ? 'warn-text' : 'muted'}` }, logs.full ? 'There is no room for logs. Remove one, or a picture you no longer use.' : say),
      h('div', { class: 'row' },
        h('button', { class: on ? 'danger grow' : 'primary grow', disabled: logs.off, onclick: () => record(on) }, on ? 'Stop recording' : 'Start recording'),
        h('button', { class: 'grow', disabled: !logs.running, onclick: () => change('POST', '/api/logs/mark', 'Mark set.') }, 'Set a mark')),
      settings().touch ? h('p', { class: 'small muted' }, 'Or on the screen: hold a finger on it for a second for a mark, two seconds and a half to start or stop recording.') : null,
    ];
  }

  const sizeText = (l) => [KIND_NAMES[LOG_KINDS.includes(l.kind) ? l.kind : 'automatic'], clockText(l.to - l.from), fmtBytes(l.bytes)].join(' · ');

  function row(l) {
    const size = h('div', { class: 'small muted' }, sizeText(l));
    sizes.set(l.id, size);
    const about = [logs.drive && l.drive === logs.drive ? 'this drive' : '', l.recording ? 'recording now' : (l.running ? 'goes on now' : ''),
      l.id === logs.next && logs.kept > 0 ? 'goes first when there is no room' : ''].filter(Boolean).join(' · ');
    return h('div', { class: 'item log', 'data-log': String(l.id) },
      h('div', { class: 'row' }, l.recording ? h('span', { class: 'rec-dot', 'aria-hidden': 'true' }) : null,
        h('div', { class: 'grow' }, h('b', null, logTitle(l)), size, about ? h('div', { class: 'small muted' }, about) : null)),
      h('div', { class: 'row actions' },
        h('button', { class: 'small', disabled: !!busy, onclick: () => view(l) }, busy === `view ${l.id}` ? 'Reading…' : 'View'),
        l.kind === 'automatic' ? h('button', { class: 'small', onclick: () => change('POST', `/api/logs/${l.id}/save`, 'Saved: a new drive does not replace it.') }, 'Save') : null,
        h('button', { class: 'small', disabled: !!busy, onclick: () => saveLogAs({ name: logFileName(l), bytes: () => read(l, 'get'), showOf: showOf(), toast }) },
          busy === `get ${l.id}` ? 'Reading…' : 'Download…'),
        h('button', { class: 'small danger', onclick: () => remove(l) }, 'Remove…')));
  }

  function room() {
    const share = logs.most > 0 ? Math.min(1, logs.kept / logs.most) : 1;
    const less = logs.most < settings().maxMB * 1024 * 1024;
    return [
      h('div', { class: 'meter', role: 'img', 'aria-label': `${Math.round(share * 100)} % of the room for logs is used` }, h('span', { style: { width: `${(share * 100).toFixed(1)}%` } })),
      h('p', { class: 'small muted' }, `Recorded and saved: ${fmtBytes(logs.kept)} of ${fmtBytes(logs.most)}, and ${logs.logs.filter((l) => l.kind !== 'automatic').length} of at most ${logs.mostLogs} logs.${less ? ' That is less than you chose, as the dashboard needs the rest for pages, pictures and profiles.' : ''} ${
        logs.next ? `When it is full, log ${logs.next} goes first.` : 'When it is full, the oldest goes first.'} The automatic logs of the last three drives come on top of that.`),
    ];
  }

  function draw() {
    if (!logs || !screen) return;
    sizes.clear();
    roomBox = h('div', null, room());
    replace(el, h('h2', null, 'Logs'),
      !logs.ready && !logs.off ? h('p', { class: 'muted' }, 'Looking which logs there are…') : [
        recorder(),
        logs.removed?.length ? h('p', { class: 'small warn-text' }, `Removed to make room: log ${logs.removed.join(', ')}.`) : null,
        logs.lostMs ? h('p', { class: 'small warn-text' }, `Writing could not keep up for ${(logs.lostMs / 1000).toFixed(1)} s. The log shows where.`) : null,
        logs.logs.length ? h('div', { class: 'list' }, logs.logs.map(row)) : h('p', { class: 'muted' }, 'There are no logs yet.'),
        roomBox],
      h('div', { class: 'row' }, h('button', { class: 'small', onclick: openFile }, 'Open a log file…')));
  }

  // The log of now grows with every look. Only its numbers are written then: a button that is drawn again loses the finger
  // on it, and the keyboard.
  function render() {
    const now = JSON.stringify([{ ...logs, now: 0, kept: 0, most: 0, all: 0, logs: logs.logs.map((l) => (l.running ? { ...l, to: 0, from: 0, bytes: 0 } : l)) }, screen?.log]);
    if (now !== drawn) {
      drawn = now;
      draw();
      return;
    }
    for (const l of logs.logs) if (l.running && sizes.has(l.id)) sizes.get(l.id).textContent = sizeText(l);
    if (roomBox) replace(roomBox, room());
  }

  replace(el, h('h2', null, 'Logs'), h('p', { class: 'muted' }, 'Loading…'));
  const timer = setInterval(() => { if (document.visibilityState === 'visible' && el.isConnected) refresh(); }, EVERY_MS);
  return {
    el, refresh,
    setScreen(config) { screen = config; drawn = ''; if (logs) render(); },
    leave: () => clearInterval(timer),
  };
}
