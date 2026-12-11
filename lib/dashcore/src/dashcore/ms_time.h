#pragma once

#include <cstdint>

// Arithmetic on millis() time stamps (uint32_t, they wrap around after 49.7 days).
//
// The plain unsigned `now - then` is only right while `then` is not later than `now`. A
// stamp that another task wrote, or one taken after the caller read `now`, can be a few ms
// later; the unsigned difference then wraps to about 49 days, so "2 s of quiet" or "within
// 500 ms" came out wrong at once. These helpers count the difference signed instead: right
// for any two stamps less than 24.8 days apart, in either order and across the wrap-around.
// Use them for every comparison of millis() times.
namespace dash {

// `nowMs - thenMs` in ms: negative when `thenMs` is later than `nowMs`.
constexpr int32_t msSince(uint32_t nowMs, uint32_t thenMs) {
    // The same as int32_t(nowMs - thenMs) on two's complement, without relying on it.
    return (nowMs - thenMs) <= 0x7FFFFFFFu ? int32_t(nowMs - thenMs)
                                           : -int32_t(~(nowMs - thenMs)) - 1;
}

// `dueMs - nowMs`: how long until `dueMs`, negative once it has passed.
constexpr int32_t msUntil(uint32_t nowMs, uint32_t dueMs) { return msSince(dueMs, nowMs); }

// True once at least `periodMs` (below 2^31) have passed since `thenMs`. A `thenMs` later
// than `nowMs` has not passed.
constexpr bool msElapsed(uint32_t nowMs, uint32_t thenMs, uint32_t periodMs) {
    return msSince(nowMs, thenMs) >= int32_t(periodMs);
}

// True when `dueMs` has come: `nowMs` is at or after it.
constexpr bool msReached(uint32_t nowMs, uint32_t dueMs) { return msSince(nowMs, dueMs) >= 0; }

// How old `thenMs` is at `nowMs`; 0 when it is later than `nowMs`.
constexpr uint32_t msAge(uint32_t nowMs, uint32_t thenMs) {
    return msSince(nowMs, thenMs) > 0 ? uint32_t(msSince(nowMs, thenMs)) : 0u;
}

}  // namespace dash
