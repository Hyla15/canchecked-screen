// The clock (web/js/model/clock.js): the phone's time zone as a POSIX TZ string for the
// dashboard, and the clock text as the firmware writes it (dash::formatClock).

import assert from 'node:assert/strict';
import { test } from 'node:test';

import { clockText, offsetMinutes, phoneClock, posixTimeZone } from '../../web/js/model/clock.js';

const DEC_2026 = Date.UTC(2026, 11, 10);

test('time zones with daylight saving time, as tzdata writes them', () => {
  assert.equal(posixTimeZone('Europe/Amsterdam', DEC_2026), 'CET-1CEST,M3.5.0,M10.5.0/3');
  assert.equal(posixTimeZone('Europe/London', DEC_2026), 'GMT0BST,M3.5.0/1,M10.5.0');
  assert.equal(posixTimeZone('America/New_York', DEC_2026), 'EST5EDT,M3.2.0,M11.1.0');
  assert.equal(posixTimeZone('America/Los_Angeles', DEC_2026), 'PST8PDT,M3.2.0,M11.1.0');
  // Southern hemisphere: summer time across the new year. Names depend on the ICU data.
  assert.match(posixTimeZone('Australia/Sydney', DEC_2026), /^[A-Za-z]{3,6}-10[A-Za-z]{3,6},M10\.1\.0,M4\.1\.0\/3$/);
  // Half an hour of daylight saving time.
  assert.match(posixTimeZone('Australia/Lord_Howe', DEC_2026), /^[A-Za-z]{3,6}-10:30[A-Za-z]{3,6}-11,M10\.1\.0,M4\.1\.0$/);
});

test('time zones without daylight saving time', () => {
  assert.equal(posixTimeZone('UTC', DEC_2026), 'UTC0');
  assert.match(posixTimeZone('Asia/Kolkata', DEC_2026), /^[A-Za-z]{3,6}-5:30$/);
  assert.match(posixTimeZone('Asia/Tokyo', DEC_2026), /^[A-Za-z]{3,6}-9$/);
  assert.match(posixTimeZone('America/Sao_Paulo', DEC_2026), /^[A-Za-z]{3,6}3$/);
  assert.equal(posixTimeZone('Not/A_Zone', DEC_2026), '');
});

test('what the dashboard accepts: letters, digits and <>+-:,./', () => {
  for (const zone of ['Europe/Amsterdam', 'America/St_Johns', 'Asia/Kathmandu', 'Pacific/Chatham', 'Africa/Casablanca']) {
    const tz = posixTimeZone(zone, DEC_2026);
    assert.match(tz, /^[A-Za-z0-9<>+\-:,./]{1,63}$/, zone);
  }
});

test('offsets in minutes', () => {
  assert.equal(offsetMinutes('Europe/Amsterdam', Date.UTC(2026, 0, 15)), 60);
  assert.equal(offsetMinutes('Europe/Amsterdam', Date.UTC(2026, 6, 15)), 120);
  // The change in the spring: 01:00 UTC on the last Sunday of March.
  assert.equal(offsetMinutes('Europe/Amsterdam', Date.UTC(2026, 2, 29, 0, 59)), 60);
  assert.equal(offsetMinutes('Europe/Amsterdam', Date.UTC(2026, 2, 29, 1, 0)), 120);
  assert.equal(offsetMinutes('Asia/Kathmandu', DEC_2026), 345);
});

test('what the page sends', () => {
  const c = phoneClock(DEC_2026);
  assert.equal(c.now, DEC_2026);
  assert.equal(typeof c.zone, 'string');
  if (c.zone) assert.equal(c.tz, posixTimeZone(c.zone, DEC_2026));
});

test('clock text as the firmware writes it', () => {
  assert.equal(clockText(14, 5, 9), '14:05');
  assert.equal(clockText(14, 5, 9, { seconds: true }), '14:05:09');
  assert.equal(clockText(14, 5, 9, { hour12: true }), '2:05 PM');
  assert.equal(clockText(0, 30, 0, { seconds: true, hour12: true }), '12:30:00 AM');
  assert.equal(clockText(12, 0, 0, { hour12: true }), '12:00 PM');
  assert.equal(clockText(7, 3, 0), '07:03');
});

test('a zone whose changes are no summer time gets its offset now, without a rule', () => {
  const { DateTimeFormat } = Intl;
  // A made-up zone that goes forward twice a year and has no names.
  const steps = [Date.UTC(2026, 3, 1), Date.UTC(2026, 8, 1)];
  Intl.DateTimeFormat = function (locale, options) {
    if (options?.timeZone !== 'Test/Forward') return new DateTimeFormat(locale, options);
    if (options.timeZoneName) throw new RangeError('no names');
    const utc = new DateTimeFormat(locale, { ...options, timeZone: 'UTC' });
    const shift = (ms) => Number(ms) + steps.filter((s) => Number(ms) >= s).length * 3600000;
    return { formatToParts: (d) => utc.formatToParts(new Date(shift(d))), resolvedOptions: () => utc.resolvedOptions() };
  };
  try {
    assert.equal(posixTimeZone('Test/Forward', DEC_2026), 'STD-2');
  } finally {
    Intl.DateTimeFormat = DateTimeFormat;
  }
});

test('a browser that does not tell its time zone', () => {
  const { DateTimeFormat } = Intl;
  Intl.DateTimeFormat = () => { throw new Error('blocked'); };
  try {
    assert.deepEqual(phoneClock(DEC_2026), { now: DEC_2026, tz: '', zone: '' });
  } finally {
    Intl.DateTimeFormat = DateTimeFormat;
  }
});
