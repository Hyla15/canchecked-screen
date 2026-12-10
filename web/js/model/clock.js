// The clock: the phone's time zone as a POSIX TZ string for the dashboard (which has no
// time zone database), and the text the clock shows (as the firmware's dash::formatClock).

const formatters = new Map();

function partsFormatter(zone) {
  let f = formatters.get(zone);
  if (!f) {
    f = new Intl.DateTimeFormat('en-US', {
      timeZone: zone, hourCycle: 'h23',
      year: 'numeric', month: 'numeric', day: 'numeric', hour: 'numeric', minute: 'numeric', second: 'numeric',
    });
    formatters.set(zone, f);
  }
  return f;
}

// Minutes the zone is ahead of UTC at the instant `ms`.
export function offsetMinutes(zone, ms) {
  const p = {};
  for (const part of partsFormatter(zone).formatToParts(new Date(ms))) p[part.type] = part.value;
  const local = Date.UTC(Number(p.year), Number(p.month) - 1, Number(p.day), Number(p.hour) % 24, Number(p.minute), Number(p.second));
  return Math.round((local - Math.floor(ms / 1000) * 1000) / 60000);
}

// The instants in the year of `ms` where the zone's offset changes (to the minute).
function transitions(zone, ms) {
  const year = new Date(ms).getUTCFullYear();
  const day = 86400000;
  const end = Date.UTC(year + 1, 0, 1);
  const out = [];
  let t = Date.UTC(year, 0, 1);
  let before = offsetMinutes(zone, t);
  while (t < end) {
    const next = Math.min(t + day, end);
    const after = offsetMinutes(zone, next);
    if (after !== before) {
      let lo = t;
      let hi = next;
      while (hi - lo > 60000) {
        const mid = lo + Math.floor((hi - lo) / 120000) * 60000;
        if (offsetMinutes(zone, mid) === before) lo = mid;
        else hi = mid;
      }
      out.push({ at: hi, from: before, to: after });
    }
    before = after;
    t = next;
  }
  return out;
}

function clockTime(minutes) {
  const h = Math.floor(minutes / 60);
  const m = minutes % 60;
  return m ? `${h}:${String(m).padStart(2, '0')}` : String(h);
}

// POSIX offsets count west of Greenwich: UTC+1 is "-1".
function posixOffset(aheadMinutes) {
  const west = -aheadMinutes;
  return `${west < 0 ? '-' : ''}${clockTime(Math.abs(west))}`;
}

// "M3.5.0/3": month, week (5 = last), weekday, and the local time before the change.
function rule(t) {
  const local = new Date(t.at + t.from * 60000);
  const month = local.getUTCMonth() + 1;
  const dom = local.getUTCDate();
  const days = new Date(Date.UTC(local.getUTCFullYear(), month, 0)).getUTCDate();
  const week = dom + 7 > days ? 5 : Math.ceil(dom / 7);
  const minutes = local.getUTCHours() * 60 + local.getUTCMinutes();
  return `M${month}.${week}.${local.getUTCDay()}${minutes === 120 ? '' : `/${clockTime(minutes)}`}`;
}

function abbreviation(zone, ms, fallback) {
  for (const locale of ['en-US', 'en-GB']) {
    try {
      const part = new Intl.DateTimeFormat(locale, { timeZone: zone, timeZoneName: 'short' })
        .formatToParts(new Date(ms)).find((p) => p.type === 'timeZoneName');
      if (part && /^[A-Za-z]{3,6}$/.test(part.value)) return part.value;
    } catch {
      // next
    }
  }
  return fallback;
}

// The POSIX TZ string of an IANA zone, with the daylight saving rule of the year of `ms`
// ("Europe/Amsterdam" -> "CET-1CEST,M3.5.0,M10.5.0/3"). "" for an unknown zone. Zones that
// change more than twice a year get their offset at `ms` without a rule.
export function posixTimeZone(zone, ms = Date.now()) {
  let changes;
  try {
    changes = transitions(zone, ms);
  } catch {
    return '';
  }
  if (changes.length !== 2) {
    const now = offsetMinutes(zone, ms);
    return `${abbreviation(zone, ms, 'STD')}${posixOffset(now)}`;
  }
  const start = changes.find((c) => c.to > c.from);
  const end = changes.find((c) => c.to < c.from);
  if (!start || !end) return `${abbreviation(zone, ms, 'STD')}${posixOffset(offsetMinutes(zone, ms))}`;
  const std = end.to;
  const dst = start.to;
  let stdName = abbreviation(zone, end.at + 3600000, 'STD');
  let dstName = abbreviation(zone, start.at + 3600000, 'DST');
  if (stdName === dstName) {
    stdName = 'STD';
    dstName = 'DST';
  }
  const dstOffset = dst - std === 60 ? '' : posixOffset(dst);
  return `${stdName}${posixOffset(std)}${dstName}${dstOffset},${rule(start)},${rule(end)}`;
}

// What the web page sends the dashboard (POST /api/time).
export function phoneClock(ms = Date.now()) {
  let zone = '';
  try {
    zone = Intl.DateTimeFormat().resolvedOptions().timeZone || '';
  } catch {
    zone = '';
  }
  return { now: ms, tz: zone ? posixTimeZone(zone, ms) : '', zone };
}

// "14:05", "14:05:09", "2:05 PM" or "2:05:09 PM".
export function clockText(hour, minute, second, { seconds = false, hour12 = false } = {}) {
  const two = (n) => String(n).padStart(2, '0');
  let suffix = '';
  let h = hour;
  if (hour12) {
    suffix = hour < 12 ? ' AM' : ' PM';
    h = hour % 12 || 12;
  }
  const hh = hour12 ? String(h) : two(h);
  return `${hh}:${two(minute)}${seconds ? `:${two(second)}` : ''}${suffix}`;
}
