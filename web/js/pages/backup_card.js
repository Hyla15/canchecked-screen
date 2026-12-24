// Update tab, the card "Backup": everything you set up as one file, and back again. The page does
// it with the dashboard's normal API; what is in the file is in profile/backup.js.

import { api } from '../api.js';
import { backgroundFiles, backupFileName, makeBackup, readBackup } from '../profile/backup.js';
import { toJsonText } from '../profile/build.js';
import { activateProfile, exportOf, listProfiles, loadedLines, storeProfile } from '../profile/device.js';
import { exportedFiles, nowIso } from '../profile/files.js';
import { ask, h, pickFile, readFile, replace, saveFile } from '../ui.js';

const quoted = (names) => names.map((n) => `"${n}"`).join(', ');

// What is going on, and what putting a backup back did: { kind, title, lines }. Not of one card: it goes on while another tab is
// open, and the card that is made when this tab opens again shows it.
const job = { busy: '', writing: false, result: null };
let shown = null;  // the card that is open: { el, render, onBusy }

/** A backup is being put back: a reload would stop it halfway. */
export const puttingBack = () => job.writing;

/** `onBusy(busy)`: a backup is being made or put back, so nothing else may start meanwhile. `busy()`: whether that is so now. */
export function createBackupCard({ ctx, onBusy = () => {} }) {
  const { catalog, toast } = ctx;
  const el = h('section', { class: 'card' });

  function progress(text) {
    job.busy = text;
    shown?.render();
  }

  async function run(text, fn) {
    if (job.busy) return;
    job.result = null;
    shown?.onBusy(true);
    progress(text);
    try {
      await fn();
    } catch (e) {
      toast(e.message || String(e), 'bad', 8000);
    } finally {
      shown?.onBusy(false);
      progress('');
    }
  }

  // ---- save --------------------------------------------------------------------------

  function save() {
    return run('Reading the settings…', async () => {
      const [info, screen, device, list] = await Promise.all([
        api('GET', '/api/info'), api('GET', '/api/screen'), api('GET', '/api/device'), listProfiles(),
      ]);
      // What the dashboard shows then are the standard pages, not those of the user.
      if (info.device.screenUnread) {
        throw new Error('No backup: the dashboard cannot read your pages and alerts now. Restart it first.');
      }
      // A profile that cannot be read has nothing to save, and would make the whole file useless.
      const good = list.profiles.filter((p) => !p.problem);
      const damaged = list.profiles.filter((p) => p.problem);
      if (!good.some((p) => p.id === list.active)) {
        throw new Error('No backup: the profile in use is damaged. Switch to another one on the Profiles tab first.');
      }
      const profiles = [];
      for (const p of good) {
        progress(`Reading the profile "${p.name}" (${profiles.length + 1} of ${good.length})…`);
        profiles.push(await exportOf(p.id));
      }
      const savedAt = nowIso();
      const text = toJsonText(makeBackup({
        savedAt, firmware: info.firmware.version, screen: screen.config, device, active: list.active, profiles,
      }));
      readBackup(text);  // a backup that cannot be put back is none
      saveFile(backupFileName(savedAt), text);
      if (damaged.length) toast(`Saved, without ${quoted(damaged.map((p) => p.name))}: damaged on the dashboard.`, 'info', 8000);
      else toast('Saved as a file. Keep it somewhere else than on this phone only.', 'ok', 5000);
    });
  }

  // ---- put back ----------------------------------------------------------------------

  // What will happen, before anything does.
  function question(backup, list) {
    const here = new Set(list.profiles.map((p) => p.id));
    const inBackup = new Set(backup.profiles.map((p) => p.profile.id));
    const names = (known) => backup.profiles.filter((p) => here.has(p.profile.id) === known).map((p) => p.profile.name);
    const stay = list.profiles.filter((p) => !inBackup.has(p.id)).map((p) => p.name);
    const facts = [
      'The screen settings, the brightness and the rotation are replaced.',
      names(true).length ? `Replaced: ${quoted(names(true))}.` : '',
      names(false).length ? `Added: ${quoted(names(false))}.` : '',
      stay.length ? `Not in the backup, so kept as they are: ${quoted(stay)}.` : '',
    ];
    const from = [backup.savedAt.slice(0, 10), backup.firmware && `version ${backup.firmware}`].filter(Boolean).join(', ');
    return ask({
      title: 'Put this backup back?',
      body: h('div', null,
        from ? h('p', { class: 'muted' }, `Saved: ${from}.`) : null,
        h('ul', { class: 'facts' }, facts.filter(Boolean).map((t) => h('li', null, t))),
        h('p', { class: 'muted' }, 'What is on the dashboard now is lost. Save a backup of it first if you may want it back.')),
      ok: 'Put it back', danger: true,
    });
  }

  // Pictures are not in a backup: which ones it shows that the dashboard does not have.
  async function missingPictures(screen) {
    const lines = [];
    const files = backgroundFiles(screen);
    if (files.length) {
      const have = new Set((await api('GET', '/api/background')).files.map((f) => f.id));
      if (files.some((id) => !have.has(id))) {
        lines.push('A page shows a picture or GIF that is not on this dashboard. Choose it again on the Display tab.');
      }
    }
    if (screen.startup && screen.startup.animation === 'custom') {
      lines.push('Your own startup picture is not in a backup. If it does not show, choose it again on the Display tab.');
    }
    return lines;
  }

  async function putBack() {
    const file = await pickFile('.json,application/json');
    if (!file) return;
    let backup;
    let list;
    try {
      backup = readBackup(await readFile(file, 'text'));
      list = await listProfiles();
      // The dashboard's own check of the screen settings, which saves nothing.
      await api('POST', '/api/preview?page=0', backup.screen);
    } catch (e) {
      toast(`Nothing was changed. ${e.message}`, 'bad', 8000);
      return;
    }
    if (!(await question(backup, list))) return;
    job.writing = true;
    await run('Putting the backup back…', async () => {
      const notes = [];
      let step = '';
      try {
        for (const [i, p] of backup.profiles.entries()) {
          const { id, name } = p.profile;
          step = `the profile "${name}"`;
          const label = `Profile "${name}" (${i + 1} of ${backup.profiles.length})`;
          const res = await storeProfile(id, exportedFiles(p), { onProgress: (text) => progress(`${label}: ${text}`) });
          notes.push(...(res.warnings || []).map((w) => `${name}: ${w}`));
        }
        step = 'the active profile';
        progress('Switching to the profile of the backup…');
        notes.push(...loadedLines(await activateProfile(backup.active)));
        step = 'the screen settings';
        progress('Putting the screen settings back…');
        notes.push(...((await api('PUT', '/api/screen', backup.screen)).warnings || []));
        step = 'the brightness and the rotation';
        await api('PUT', '/api/device', backup.device);
      } catch (e) {
        job.result = {
          kind: 'bad', title: `Stopped at ${step}`,
          lines: [e.message, 'What came before it is back already; the rest is as it was. Put the same backup back again to finish it.'],
        };
        return;
      } finally {
        await catalog.get(true).catch(() => null);  // without an answer the next page asks
      }
      const pictures = await missingPictures(backup.screen).catch(() => []);
      job.result = {
        kind: pictures.length ? 'warn' : 'ok', title: 'The backup is back',
        lines: [...pictures, ...new Set(notes)],
      };
    });
    job.writing = false;
    const { result } = job;
    if (!shown && result) toast([result.title, ...result.lines].join('. ').replace(/\.\./g, '.'), result.kind === 'bad' ? 'bad' : 'info', 12000);
  }

  // ---- drawing -----------------------------------------------------------------------

  function render() {
    const { busy, result } = job;
    replace(el, h('div', { class: 'stack' },
      h('h2', null, 'Backup'),
      h('p', { class: 'small muted' }, 'Your pages, values, alerts, brightness and all profiles in one file. Not in it: the Wi-Fi settings, and your pictures and GIFs.'),
      busy ? h('div', { class: 'banner banner-info', role: 'status', style: { margin: 0 } }, busy) : null,
      result ? h('div', { class: `banner banner-${result.kind}`, role: 'status', style: { margin: 0 } },
        h('strong', null, result.title), result.lines.map((t) => h('div', { class: 'small' }, t))) : null,
      h('div', { class: 'row' },
        h('button', { class: 'primary', disabled: !!busy, onclick: save }, 'Save a backup'),
        h('button', { disabled: !!busy, onclick: putBack }, 'Put a backup back'))));
  }

  render();
  const card = { el, render, onBusy, busy: () => !!job.busy };
  shown = card;
  return {
    ...card,
    destroy() {
      if (shown !== card) return;  // another one is open by now
      shown = null;
      if (!job.busy) job.result = null;  // it was seen
    },
  };
}
