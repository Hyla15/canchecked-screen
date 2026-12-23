// What the dashboard logs (display.json "log", as dash::LogConfig): the last minutes of every drive by itself, what somebody
// records, and which values, how often and how much of it is kept.

import { LOG_RATE, MAX_LOG_VALUES } from './log_file.js';

export { LOG_RATE, MAX_LOG_VALUES };
export const LOG_MINUTES = [5, 15, 30];
export const LOG_MB = { min: 1, max: 8 };
export const LOG_DEFAULTS = { auto: true, minutes: 15, rate: 10, maxMB: 4, touch: true, values: [] };

const whole = (v, { min, max }, dflt) => (Number.isFinite(v) ? Math.max(min, Math.min(max, Math.round(v))) : dflt);

/** The settings, whole and valid. `values`: [] is the value list. */
export function logOf(cfg) {
  const o = cfg?.log && typeof cfg.log === 'object' ? cfg.log : {};
  return {
    auto: typeof o.auto === 'boolean' ? o.auto : LOG_DEFAULTS.auto,
    minutes: LOG_MINUTES.includes(o.minutes) ? o.minutes : LOG_DEFAULTS.minutes,
    rate: whole(o.rate, LOG_RATE, LOG_DEFAULTS.rate),
    maxMB: whole(o.maxMB, LOG_MB, LOG_DEFAULTS.maxMB),
    touch: typeof o.touch === 'boolean' ? o.touch : LOG_DEFAULTS.touch,
    values: Array.isArray(o.values) ? [...new Set(o.values.filter((k) => typeof k === 'string' && k))].slice(0, MAX_LOG_VALUES) : [],
  };
}

/** Puts them in `cfg` as the firmware writes them: nothing when all is as usual, so that a file of before stays the same. */
export function setLog(cfg, log) {
  const { values, ...rest } = logOf({ log });
  const usual = Object.keys(rest).every((k) => rest[k] === LOG_DEFAULTS[k]) && !values.length;
  if (usual) delete cfg.log;
  else cfg.log = { ...rest, ...(values.length ? { values } : {}) };
}

/** The keys that are logged: those that were chosen, or what the value list shows. */
export function logKeys(cfg) {
  const { values } = logOf(cfg);
  return (values.length ? values : (cfg?.values || []).filter((v) => v.enabled !== false).map((v) => v.key)).slice(0, MAX_LOG_VALUES);
}

/** Whether the value `key` was chosen for the logs. */
export const logLooksAt = (cfg, key) => logOf(cfg).values.includes(key);

/** Takes a value out of them. */
export function removeFromLog(cfg, key) {
  if (!logLooksAt(cfg, key)) return;
  const log = logOf(cfg);
  setLog(cfg, { ...log, values: log.values.filter((k) => k !== key) });
}

/**
 * The Display tab keeps a draft of display.json while the Logs tab saves other log settings: puts those in the
 * draft (`stored`: { base, draft, ... }), or saving it would bring the old ones back. What the draft had taken out of the logs, with
 * a difference that it removed, stays out. Returns the new one, or null without a draft.
 */
export function draftWithLog(stored, saved) {
  if (!stored?.draft || !stored.base) return null;
  const gone = logOf(stored.base).values.filter((k) => !logLooksAt(stored.draft, k));
  const next = structuredClone(stored);
  const log = logOf(saved);
  setLog(next.base, log);
  setLog(next.draft, { ...log, values: log.values.filter((k) => !gone.includes(k)) });
  return next;
}
