// The steps of putting firmware on the dashboard, shown as one bar (pages/firmware_progress.js): a
// file that the page sends, a release that the dashboard downloads, or the firmware it had before;
// then the restart, and the trial in which the new firmware has to prove itself. Pure functions,
// tested with node (test/js/firmware_steps.test.mjs).

// The part of the bar each step fills, per way. Sending or downloading takes the longest; the
// restart and the trial take about 5 and 10 s.
const WAYS = {
  file: [['send', 0.7], ['restart', 0.1], ['trial', 0.2]],
  online: [['send', 0.7], ['restart', 0.1], ['trial', 0.2]],
  back: [['restart', 0.35], ['trial', 0.65]],
};

// How long the steps that cannot be measured usually take, in ms.
export const EXPECTED_MS = { restart: 5000, trial: 10000 };

/**
 * Where the bar is (0..1) for `way` ("file", "online" or "back"): in `step` ("send", "restart",
 * "trial"), `part` (0..1) of the way through it. "done" is the end.
 */
export function barFraction(way, step, part = 0) {
  if (step === 'done') return 1;
  let before = 0;
  for (const [name, share] of WAYS[way]) {
    if (name === step) return before + share * Math.min(1, Math.max(0, part));
    before += share;
  }
  return before;
}

/** How far a step that cannot be measured is after `ms`: it nears its end, and gets there only when it is over. */
export function waitedPart(ms, expectedMs) {
  return Math.min(0.95, 1 - Math.exp(-Math.max(0, ms) / expectedMs));
}

/**
 * What a look at the dashboard says after it was asked for firmware that it starts from `slot` (an app
 * slot as GET /api/update names them, "app0" or "app1"). `before`: the last look before it was asked,
 * { uptimeS, sinceMs }: its uptime then, and the time since that look. `answer`: GET /api/update and
 * GET /api/info as { update, info }, or null when it did not answer.
 *  - "restart": no answer, or still the firmware from before the restart;
 *  - "trial": the new firmware runs and is being tried out;
 *  - "done": it runs, and it is kept;
 *  - "back": the dashboard went back to the other firmware.
 */
export function afterRestart(answer, before, slot) {
  if (!answer) return 'restart';
  const { update, info } = answer;
  // Without a restart the uptime has gone on with the time; a second's margin, as it is in whole
  // seconds.
  const uptimeS = info && info.device ? info.device.uptimeS : NaN;
  if (!Number.isFinite(uptimeS) || uptimeS >= before.uptimeS + before.sinceMs / 1000 - 1) return 'restart';
  if (update.running !== slot) return 'back';
  return update.pendingVerify ? 'trial' : 'done';
}
