// The progress of putting firmware on the dashboard, the same card for a file, a release from GitHub
// and the firmware it had before (pages/update.js): one bar from the start until the new firmware
// has proven itself (model/firmware_steps.js), and then what came of it.

import { api } from '../api.js';
import { EXPECTED_MS, afterRestart, barFraction, waitedPart } from '../model/firmware_steps.js';
import { h, replace } from '../ui.js';

const POWER_NOTE = "Keep the ignition on and don't disconnect power. Keep this page open.";
export const NOT_BACK = 'The dashboard did not come back. Reconnect to its Wi-Fi and reload this page.';

const WORDS = {
  restart: 'Restarting…',
  trial: 'Trying it out: it is kept once it has run normally for a few seconds.',
};
const LOOK_MS = 1000;    // between two looks at the dashboard
const DRAW_MS = 250;     // the bar moves on meanwhile
const ANSWER_MS = 3000;  // a look that takes longer counts as no answer
const LOST_LOOKS = 60;   // looks in a row without an answer: it did not come back
const SURE_LOOKS = 12;   // it restarts within a few seconds after a file, or not at all
const MOST_LOOKS = 300;  // it answers, but its trial never ends

const sleep = (ms) => new Promise((r) => { setTimeout(r, ms); });

/**
 * `way`: "file", "online" or "back" (model/firmware_steps.js); `title`; `note`: one more line under
 * the power note, or none. Returns:
 *  - el: the card's contents;
 *  - show(part, text): how far the sending or the download is (0..1), in words;
 *  - follow({ slot, before, firstMs }): see below;
 *  - end(kind, text, detail): what came of it, "ok" or "bad";
 *  - stop(): the page is left.
 */
export function createFirmwareProgress({ way, title, note = '' }) {
  const bar = h('div');
  const words = h('p', { class: 'muted' });
  const outcome = h('div', { hidden: true });
  // What to keep in mind while it lasts: gone once it is over.
  const notes = h('div', { class: 'stack' }, h('p', { class: 'small' }, POWER_NOTE),
    note ? h('p', { class: 'small muted' }, note) : null);
  const el = h('div', { class: 'stack' },
    h('h2', null, title),
    h('div', { class: 'progress', role: 'progressbar' }, bar),
    words, outcome, notes);
  let stopped = false;

  function draw(fraction, text) {
    bar.style.width = `${Math.round(fraction * 100)}%`;
    words.textContent = text;
  }

  // The dashboard was asked to restart into the firmware in `slot`. Follows the restart and the trial
  // until it is clear what came of it, looking from `firstMs` on (it has to restart first). `before`: { uptimeS, at } of the last look before it was asked (Date.now()).
  // Resolves to { result, update }: "done", "back" (it went back to the other firmware), "lost" (no
  // answer) or "stopped". `unsure`: it did not say that it restarts; "same" when it goes on as it was.
  async function follow({ slot, before, firstMs = 0, unsure = false }) {
    let same = 0;
    let step = 'restart';
    let stepAt = Date.now();
    const drawStep = () => draw(barFraction(way, step, waitedPart(Date.now() - stepAt, EXPECTED_MS[step])), WORDS[step]);
    const pause = async (ms) => {
      for (let t = 0; t < ms && !stopped; t += DRAW_MS) {
        drawStep();
        await sleep(Math.min(DRAW_MS, ms - t));
      }
    };

    drawStep();
    await pause(firstMs);
    let fails = 0;
    let backs = 0;
    for (let look = 0; look < MOST_LOOKS && !stopped; look++) {
      // From when it is asked, not answered: a slow answer has an uptime from before it arrived.
      const sinceMs = Date.now() - before.at;
      let answer = null;
      try {
        const [update, info] = await Promise.all([
          api('GET', '/api/update', undefined, { timeout: ANSWER_MS }),
          api('GET', '/api/info', undefined, { timeout: ANSWER_MS }),
        ]);
        answer = { update, info };
        fails = 0;
      } catch (e) {
        if (++fails >= LOST_LOOKS) return { result: 'lost' };
      }
      if (stopped) break;
      const now = afterRestart(answer, { uptimeS: before.uptimeS, sinceMs }, slot);
      // Its two answers can lie on both sides of the restart; going back stays when it is real.
      backs = now === 'back' ? backs + 1 : 0;
      if (now === 'done' || backs >= 2) return { result: now, update: answer.update };
      if (unsure && answer && now === 'restart' && ++same >= SURE_LOOKS) return { result: 'same', update: answer.update };
      if (now !== step && now !== 'back') {
        step = now;
        stepAt = Date.now();
      }
      await pause(LOOK_MS);
    }
    return { result: stopped ? 'stopped' : 'lost' };
  }

  function end(kind, text, detail = '') {
    notes.hidden = true;
    if (kind === 'ok') {
      draw(1, text);
      return;
    }
    words.hidden = true;
    outcome.hidden = false;
    replace(outcome, h('div', { class: 'banner banner-bad', style: { margin: 0 } }, text,
      detail ? h('div', { class: 'small' }, detail) : null));
  }

  return {
    el,
    show: (part, text) => draw(barFraction(way, 'send', part), text),
    follow,
    end,
    stop: () => { stopped = true; },
  };
}
