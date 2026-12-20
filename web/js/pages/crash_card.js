// Update tab, the card "Crash report": why the dashboard crashed the last time, to read, to save and
// to send on. Only there when there is a report; the dashboard makes it without anything private.

import { api } from '../api.js';
import { ask, h, replace, saveFile } from '../ui.js';

export function createCrashCard({ ctx }) {
  const { toast } = ctx;
  const el = h('section', { class: 'card', hidden: true });
  let report = null;  // { version, text }
  let uptime = 0;

  // `device` of /api/info, each time it is read.
  async function update(device) {
    if (device.uptimeS < uptime) report = null;  // it started again: there may be a newer one
    uptime = device.uptimeS;
    if (!device.crashReport) report = null;
    else if (!report) report = await api('GET', '/api/crash').catch(() => null);  // asked again the next time
    render();
  }

  function save() {
    saveFile(`crash-${report.version}.txt`, report.text, 'text/plain');
  }

  async function remove() {
    if (!(await ask({ title: 'Delete the crash report?', body: 'Download it first if you want to send it to someone. It cannot be made again.', ok: 'Delete', danger: true }))) return;
    try {
      await api('DELETE', '/api/crash');
    } catch (e) {
      toast(`Not deleted: ${e.message}`, 'bad');
      return;
    }
    report = null;
    render();
  }

  let shown = null;
  function render() {
    if (report === shown) return;  // so a selected text stays selected
    shown = report;
    el.hidden = !report;
    if (!report) return replace(el);
    replace(el, h('h2', null, 'Crash report'),
      h('p', { class: 'small muted' }, 'The dashboard crashed and started again by itself. This is what it knows about it. There are no passwords, network names or settings in it, so you can send it to someone who can help.'),
      h('pre', { class: 'report' }, report.text),
      h('div', { class: 'row end' },
        h('button', { onclick: remove }, 'Delete'), h('button', { class: 'primary', onclick: save }, 'Download')));
  }

  return { el, update };
}
