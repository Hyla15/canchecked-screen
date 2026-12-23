// The logs of the mock server, as src/app/logs.cpp keeps them on the dashboard (docs/web-api.md, "Logs"): the last minutes of
// a few made-up drives, one that was recorded, and the drive of now, which goes on with what is on the bus. In memory. The
// dashboard keeps files that logs share; here every log only has a part of a drive.

import { logEncoder, logFileStart } from '../web/js/model/log_file.js';
import { logKeys, logOf } from '../web/js/model/log_settings.js';
import { driveValues } from './mock_maps.mjs';

const MINUTE = 60 * 1000;
const RESERVE = 1024 * 1024;
const NONE = [404, { ok: false, error: 'There is no such log. It may have made way for a newer one.' }];
const DRIVES = 3;
const MOST_KEPT = 50;   // as dash::LogIndex::kMostKept
const MOST_NOTED = 20;  // of those that went

export class MockLogs {
  #drives = new Map();  // id -> { head, samples: [[ms, values]], marks, gaps }
  #logs = [];           // { id, kind, drive, from, to (0: goes on), }
  #last = 0;
  #removed = [];
  #recording = 0;
  #wantsRecording = false;
  #now = 0;             // the drive of now
  #dueMs = 0;
  #bytes = new Map();   // sizes that were counted

  /** `screen()`: display.json; `entryOf(key)`: { label, unit, decimals, available }; `now()`: the values on the bus; `free()`: bytes of the storage
   *  without logs; `alarms()`: the names of the alerts that are on. */
  constructor(options) {
    Object.assign(this, options, { t0: Date.now() });
    this.#past(15);
    this.#past(4, { gap: true });
    const drive = this.#past(15, { marks: true });
    this.#logs.push({ id: ++this.#last, kind: 'recorded', drive, from: 5 * MINUTE, to: 9 * MINUTE });
  }

  ms() { return Date.now() - this.t0; }

  #head() {
    const { rate } = logOf(this.screen());
    const values = logKeys(this.screen()).map((key) => ({ key, e: this.entryOf(key) })).filter(({ e }) => e?.available)
      .map(({ key, e }) => ({ key, label: this.screen().values.find((v) => v.key === key)?.label || e.label || key, unit: e.ownUnit ?? e.unit ?? '', decimals: Math.min(6, (e.decimals ?? 0) + 1) }));
    return { everyMs: Math.floor(1000 / rate), profile: this.profile(), values };
  }

  #past(minutes, { gap, marks } = {}) {
    const id = ++this.#last;
    const head = this.#head();
    const usual = this.now();
    const samples = [];
    const [gapFrom, gapTo] = gap ? [100 * 1000, 104 * 1000] : [0, 0];
    for (let ms = 3000; ms <= minutes * MINUTE; ms += head.everyMs) {
      if (ms > gapFrom && ms < gapTo) continue;
      const value = driveValues(ms, (key) => usual[key] ?? null);
      const lat = 0.8 * Math.sin(ms / 2300);
      const own = { g_lat: lat, g_long: 0.4 * Math.sin(ms / 3100), g_total: Math.abs(lat) };
      samples.push([ms, head.values.map((v) => own[v.key] ?? value(v.key))]);
    }
    this.#drives.set(id, {
      head, samples, gaps: gap ? [[gapFrom, gapTo]] : [],
      marks: marks ? [{ ms: 6 * MINUTE + 12300, kind: 'alarm', text: 'Oil P: LOW' }, { ms: 7 * MINUTE + 4000, kind: 'hand', text: '' }] : [],
    });
    this.#logs.push({ id, kind: 'automatic', drive: id, from: 3000, to: minutes * MINUTE });
    return id;
  }

  /** With the values on the bus, often; not with those of the demo. */
  step() {
    const settings = logOf(this.screen());
    const ms = this.ms();
    if ((!settings.auto && !this.#wantsRecording) || ms < this.#dueMs) return;
    const head = this.#head();
    this.#dueMs = Math.max(this.#dueMs + head.everyMs, ms);
    const now = this.now();
    if (!head.values.length || !Object.values(now).some((v) => v !== null)) return;
    if (!this.#now) {
      this.#now = ++this.#last;
      this.#drives.set(this.#now, { head, samples: [], marks: [], gaps: [], fresh: true });
    }
    const drive = this.#drives.get(this.#now);
    if (JSON.stringify(drive.head) !== JSON.stringify(head)) {  // other values: this mock then begins the drive again
      drive.head = head;
      drive.samples = [];
    }
    const mine = this.#logs.find((l) => l.drive === this.#now && l.kind === 'automatic' && !l.to);
    const add = (kind) => {
      const id = drive.fresh ? this.#now : ++this.#last;
      drive.fresh = false;
      this.#logs.push({ id, kind, drive: this.#now, from: ms, to: 0 });
      return id;
    };
    if (settings.auto && !mine) add('automatic');
    if (!settings.auto && mine) mine.to = ms;
    if (this.#wantsRecording && !this.#recording) this.#recording = add('recorded');
    drive.samples.push([ms, head.values.map((v) => now[v.key] ?? null)]);
    drive.last = ms;
    // One more long enough drive than there may be: the oldest goes.
    const drives = this.#logs.filter((l) => l.kind === 'automatic' && this.#span(l).to - this.#span(l).from >= MINUTE);
    for (const old of drives.slice(0, Math.max(0, drives.length - DRIVES))) this.#logs = this.#logs.filter((l) => l !== old);
  }

  #span(l) {
    const to = l.to || this.#drives.get(l.drive).last || l.from;
    const window = logOf(this.screen()).minutes * MINUTE;
    return { from: l.kind === 'automatic' && !l.to ? Math.max(l.from, to - window) : l.from, to };
  }

  // The file, without what it starts with.
  #blocks(l) {
    const drive = this.#drives.get(l.drive);
    const { from, to } = this.#span(l);
    const e = logEncoder();
    e.head(drive.head);
    const out = [];
    const inside = (ms) => ms >= from && ms <= to;
    for (const m of drive.marks) if (inside(m.ms)) e.mark(m);
    for (const [a, b] of drive.gaps) if (b > from && a < to) e.gap(a, b);
    let written = 0;
    for (const [ms, values] of drive.samples) {
      if (!inside(ms)) continue;
      e.sample(Math.round(ms), values);
      if (ms - written < 4000) continue;
      out.push(e.take());
      written = ms;
    }
    out.push(e.take());
    return Buffer.concat(out);
  }

  // About, for one that goes on: counting it all again for every look takes long.
  #size(l) {
    const { from, to } = this.#span(l);
    const key = `${l.id} ${from} ${Math.floor(to / 60000)}`;
    if (!this.#bytes.has(key)) this.#bytes.set(key, this.#blocks(l).length);
    return this.#bytes.get(key);
  }

  used() { return this.#logs.reduce((n, l) => n + this.#size(l), 0); }

  #kept() { return this.#logs.filter((l) => l.kind !== 'automatic'); }

  #giveUp(old) {
    if (old.kind !== 'automatic') this.#removed = [...this.#removed, old.id].slice(-MOST_NOTED);
    if (old.id === this.#recording) this.record(false);
    this.#logs = this.#logs.filter((l) => l !== old);
    return old.id;
  }

  // Recorded and saved logs over the limits, in bytes and in number: the oldest goes, but never the newest or the one that is recorded.
  #limit() {
    const most = this.#most();
    for (;;) {
      const kept = this.#kept();
      if (kept.length <= MOST_KEPT && kept.reduce((n, l) => n + this.#size(l), 0) <= most) return;
      const old = kept.slice(0, -1).find((l) => l.id !== this.#recording);
      if (!old) return;
      this.#giveUp(old);
    }
  }

  /** Whether `bytes` can be free, if it has to be without any log. Takes nothing away. */
  canMakeRoom(bytes) { return this.free() >= bytes; }

  /** Right before something is stored: the logs that have to make way for it. Returns { ok, gone }, with their numbers. */
  makeRoom(bytes) {
    const gone = [];
    if (!this.canMakeRoom(bytes)) return { ok: false, gone };
    while (this.free() - this.used() < bytes && this.#logs.length) {
      const old = this.#logs.find((l) => l.kind === 'automatic' && l.drive !== this.#now) || this.#kept().find((l) => l.id !== this.#recording) || this.#logs[0];
      gone.push(this.#giveUp(old));
    }
    return { ok: true, gone };
  }

  #most() { return Math.max(0, Math.min(logOf(this.screen()).maxMB * 1024 * 1024, this.free() - RESERVE)); }

  status() {
    this.#limit();
    const kept = this.#kept();
    const next = kept.find((l) => l.id !== this.#recording);
    return {
      ready: true, off: false, running: !!this.#now, recording: this.#wantsRecording, full: false, now: Math.round(this.ms()),
      kept: kept.reduce((n, l) => n + this.#size(l), 0), most: this.#most(), all: this.used(), ...(next ? { next: next.id } : {}), removed: this.#removed, mostLogs: MOST_KEPT, ...(this.#now ? { drive: this.#now } : {}),
      logs: [...this.#logs].reverse().map((l) => {
        const { from, to } = this.#span(l);
        return {
          id: l.id, kind: l.kind, drive: l.drive, from: Math.round(from), to: Math.round(to), bytes: this.#size(l),
          ...(l.drive === this.#now && !l.to ? { running: true } : {}), ...(l.id === this.#recording ? { recording: true } : {}),
        };
      }),
    };
  }

  file(id) {
    const l = this.#logs.find((x) => x.id === id);
    if (!l) return NONE;
    const { from, to } = this.#span(l);
    const start = logFileStart({ id, kind: l.kind, from: Math.round(from), to: Math.round(to), firmware: 'mock' });
    return { raw: Buffer.concat([start, this.#blocks(l)]), type: 'application/octet-stream' };
  }

  remove(id) {
    if (!this.#logs.some((l) => l.id === id)) return NONE;
    if (id === this.#recording) this.record(false);
    this.#logs = this.#logs.filter((l) => l.id !== id);
    return { ok: true };
  }

  save(id) {
    const l = this.#logs.find((x) => x.id === id && x.kind === 'automatic');
    if (!l) return NONE;
    if (l.to) l.kind = 'saved';
    else this.#logs.push({ id: ++this.#last, kind: 'saved', drive: l.drive, ...this.#span(l) });
    return { ok: true };
  }

  record(on) {
    this.#wantsRecording = on;
    if (!on && this.#recording) {
      const l = this.#logs.find((x) => x.id === this.#recording);
      if (l) l.to = Math.max(l.from + 1, this.ms());
      this.#recording = 0;
    }
    return { ok: true };
  }

  mark(kind = 'hand', text = '') {
    if (!this.#now) return [409, { ok: false, error: 'Nothing is logged now, so there is nothing to mark.' }];
    this.#drives.get(this.#now).marks.push({ ms: Math.round(this.ms()), kind, text });
    return { ok: true };
  }

  /** POST /api/logs/<what>. */
  post(what) {
    if (what === 'start' || what === 'stop') return this.record(what === 'start');
    if (what === 'mark') return this.mark();
    const save = /^(\d{1,9})\/save$/.exec(what);
    return save ? this.save(Number(save[1])) : [404, { ok: false, error: 'There is no such address.' }];
  }
}
