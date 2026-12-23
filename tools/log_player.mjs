// Plays a log that was downloaded from the dashboard (docs/profile-schema.md, "Log file") at its own speed or faster: for the
// mock server (tools/mock_server.mjs --replay) and the simulator (tools/replay_log.mjs).

import { readFileSync } from 'node:fs';

import { readLog } from '../web/js/model/log_file.js';

export const MAX_SPEED = 50;

/** A number of times as fast, from the command line. */
export function speedOf(text) {
  const speed = Number(text);
  if (!(speed > 0) || speed > MAX_SPEED) throw new Error(`The speed is a number of times as fast: more than 0, at most ${MAX_SPEED}.`);
  return speed;
}

/** A log file; throws an English message when it is none, or empty. */
export function openLog(path) {
  const log = readLog(new Uint8Array(readFileSync(path)));
  if (!log.times.length) throw new Error('There is nothing in this log.');
  return log;
}

export class LogPlayer {
  #at = -1;       // the sample of now
  #round = 0;     // how often it began again

  /** `begin`: when it starts, on the clock that advance() gets. `loop`: again after the end, a second later. */
  constructor(log, { speed = 1, begin = 0, loop = true } = {}) {
    Object.assign(this, { log, speed, begin, loop });
    this.length = log.times.at(-1) - log.times[0] + 1000;
    this.quietMs = Math.max(3 * log.everyMs, 1000);
    this.quiet = true;  // the ECU sent nothing then
  }

  ended(now) { return !this.loop && (now - this.begin) * this.speed >= this.length; }

  /**
   * Goes on to `now`, by way of every sample in between: yields for each its time, on a clock that only goes on, also
   * when the log begins again. values() is what that sample has.
   */
  * advance(now) {
    const { times } = this.log;
    const total = (now - this.begin) * this.speed;
    for (;;) {
      if (this.#at + 1 >= times.length) {
        if (!this.loop || total < (this.#round + 1) * this.length) break;
        this.#round++;
        this.#at = -1;
      }
      const ms = this.#round * this.length + times[this.#at + 1] - times[0];
      if (ms > total) break;
      this.#at++;
      yield ms;
    }
    this.quiet = this.#at < 0 || total - (this.#round * this.length + times[this.#at] - times[0]) > this.quietMs;
  }

  /** Where the log is, in ms from its start. */
  get ms() { return this.#at < 0 ? 0 : this.log.times[this.#at] - this.log.times[0]; }

  /** What was measured then, by key: null for what was not there, all of it while the ECU was silent. */
  values() {
    return Object.fromEntries(this.log.values.map((v) => {
      const x = this.#at < 0 || this.quiet ? NaN : v.data[this.#at];
      return [v.key, Number.isNaN(x) ? null : x];
    }));
  }

  /** The marks between two times from its start. */
  marks(from, to) {
    const zero = this.log.times[0];
    return this.log.marks.filter((m) => m.ms - zero >= from && m.ms - zero < to);
  }
}
