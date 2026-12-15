// The Live tab's line about CAN bus errors, from the live message's `can` object: `err`
// errors and `fpm` frames in the last `win` seconds (up to a minute; see docs/web-api.md).
// The percentage is errors per frame attempt (frames + errors), as the console's "stats".

export function busErrorPercent(errors, frames) {
  const attempts = errors + frames;
  return attempts > 0 ? (100 * errors) / attempts : 0;
}

export function busErrorsText(can) {
  const win = Number(can && can.win) || 0;
  if (!win) return 'Not counted yet';
  const err = Number(can.err) || 0;
  const frames = Number(can.fpm) || 0;
  const span = win >= 60 ? 'the last minute' : `the last ${win} s`;
  if (!err) return `None in ${span}`;
  const pct = busErrorPercent(err, frames);
  const pctText = pct < 0.01 ? 'under 0.01' : pct < 10 ? pct.toFixed(2) : pct.toFixed(0);
  return `${err} in ${span} (${pctText} % of ${err + frames} frames)`;
}
