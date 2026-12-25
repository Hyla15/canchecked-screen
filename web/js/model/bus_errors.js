// The Live tab's line about CAN bus errors, from the live message's `can` object: `err`
// errors and `fpm` frames in the last `win` seconds (up to a minute; see docs/web-api.md).
// The percentage is errors per frame attempt (frames + errors), as the console's "stats".
// With too many of them the state is "errors": the dashboard then only listens, for `wait` more seconds
// at least (dash::BusGuard in the firmware). `alone`: nobody else on the bus acknowledges the ECU's frames, so
// there are no new values meanwhile, and the dashboard does not wait long (dash::BusCompany).

export function busErrorPercent(errors, frames) {
  const attempts = errors + frames;
  return attempts > 0 ? (100 * errors) / attempts : 0;
}

export function busStateText(can) {
  if (can.state === 'failed') return 'failed: the CAN controller did not start; trying again';
  if (can.state === 'errors') return 'too many bus errors: a bad contact, or another bitrate than the ECU';
  return can.state || '?';
}

export function busModeText(can) {
  if (!can.lo) return 'Normal (acknowledges, never sends)';
  if (can.state !== 'errors') return 'Listen only (never acknowledges)';
  const wait = Number(can.wait) || 0;
  return `Listen only, so as not to disturb the ECU, until the bus is quiet${wait ? ` (at least ${wait} s more)` : ''}`
    + (can.alone ? '. Only the ECU and this dashboard are on the bus, so no new values come in until then' : '');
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
