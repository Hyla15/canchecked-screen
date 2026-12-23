#pragma once

#include <cstdint>

// Arithmetic on millis() time stamps (uint32_t, they wrap around after 49.7 days).
//
// The plain unsigned `now - then` is only right while `then` is not later than `now`. A
// stamp that another task wrote, or one taken after the caller read `now`, can be a few ms
// later; the unsigned difference then wraps to about 49 days, so "2 s of quiet" or "within
// 500 ms" came out wrong at once. With these helpers a stamp up to a minute later than `now` is brand new, and
// any other one is as old as it seems: right up to 49.6 days, also for what was not looked at for weeks. (Counted
// signed, a stamp of 25 days ago would be one of the future, so brand new again for the next 25 days.)
// Use them for every comparison of millis() times.
namespace dash {

// A stamp that is later than `now` by no more than this was written just now by another task.
constexpr uint32_t kMsMostAhead = 60000;


// `nowMs - thenMs` in ms: negative when `thenMs` is later than `nowMs`. For two stamps less than 24.8 days apart: of
// something that goes on all the time, or that is due soon.
constexpr int32_t msSince(uint32_t nowMs, uint32_t thenMs) {
    // The same as int32_t(nowMs - thenMs) on two's complement, without relying on it.
    return (nowMs - thenMs) <= 0x7FFFFFFFu ? int32_t(nowMs - thenMs)
                                           : -int32_t(~(nowMs - thenMs)) - 1;
}

// `dueMs - nowMs`: how long until `dueMs`, negative once it has passed.
constexpr int32_t msUntil(uint32_t nowMs, uint32_t dueMs) { return msSince(dueMs, nowMs); }

constexpr bool msJustAhead(uint32_t nowMs, uint32_t thenMs) { return thenMs != nowMs && thenMs - nowMs <= kMsMostAhead; }

// True once at least `periodMs` have passed since `thenMs`. A `thenMs` just later than `nowMs` has not passed.
constexpr bool msElapsed(uint32_t nowMs, uint32_t thenMs, uint32_t periodMs) {
    return !msJustAhead(nowMs, thenMs) && nowMs - thenMs >= periodMs;
}

// True when `dueMs` has come: `nowMs` is at or after it. For what is looked at all the time.
constexpr bool msReached(uint32_t nowMs, uint32_t dueMs) { return msSince(nowMs, dueMs) >= 0; }

// The same for what may not have been looked at for weeks. `mostMs`: it was never due later than that from then on.
constexpr bool msDue(uint32_t nowMs, uint32_t dueMs, uint32_t mostMs) { return dueMs - nowMs - 1 >= mostMs; }

// How old `thenMs` is at `nowMs`; 0 when it is just later than `nowMs`.
constexpr uint32_t msAge(uint32_t nowMs, uint32_t thenMs) { return msJustAhead(nowMs, thenMs) ? 0u : nowMs - thenMs; }

}  // namespace dash
