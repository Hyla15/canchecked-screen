#pragma once

#include <cmath>
#include <cstdint>

// What a loop per pixel needs and the ESP32-S3 has no instruction for: there a division, sqrtf(),
// floorf() and ceilf() are calls that take 100 to 500 clock cycles. These take 10 to 30, and are a
// little less exact.

#define DASH_ALWAYS_INLINE inline __attribute__((always_inline))

namespace dash {

// The bits of a number, as they are. Not std::memcpy: ESP-IDF builds with -fno-builtin-memcpy, which
// makes that a call.
DASH_ALWAYS_INLINE float floatOfBits(uint32_t bits) {
    float v;
    __builtin_memcpy(&v, &bits, sizeof v);
    return v;
}

DASH_ALWAYS_INLINE uint32_t bitsOfFloat(float v) {
    uint32_t bits;
    __builtin_memcpy(&bits, &v, sizeof bits);
    return bits;
}

// The square root, 0 for less than 0; within 0.000001 of its size.
DASH_ALWAYS_INLINE float fastRoot(float v) {
    if (v <= 0) return 0;
    const float half = 0.5f * v;
    float r = floatOfBits(0x5F375A86u - (bitsOfFloat(v) >> 1));  // 1 / root, nearly; better twice
    r *= 1.5f - half * r * r;
    r *= 1.5f - half * r * r;
    r *= v;                                                      // the root; once more
    return r + (v - r * r) * 0.5f * floatOfBits(0x7EF311C3u - bitsOfFloat(r));
}

// 1 / v, for v over 0; within 0.000001 of its size.
DASH_ALWAYS_INLINE float fastInverse(float v) {
    float r = floatOfBits(0x7EF311C3u - bitsOfFloat(v));
    r *= 2.0f - v * r;
    r *= 2.0f - v * r;
    r *= 2.0f - v * r;
    return r;
}

// `v` rounded down, and up, within lo..hi (0 or more).
DASH_ALWAYS_INLINE int clampDown(float v, int lo, int hi) { return v <= float(lo) ? lo : (v >= float(hi) ? hi : int(v)); }
DASH_ALWAYS_INLINE int clampUp(float v, int lo, int hi) {
    if (v <= float(lo)) return lo;
    if (v >= float(hi)) return hi;
    const int down = int(v);
    return float(down) < v ? down + 1 : down;
}

// The angle of (x, y), from -pi to pi: within 0.00002 of std::atan2.
DASH_ALWAYS_INLINE float fastAngle(float y, float x) {
    constexpr float kHalfTurn = 3.14159265f;
    const float ax = std::fabs(x), ay = std::fabs(y);
    const float big = ax > ay ? ax : ay;
    if (big <= 0) return 0;
    const float z = (ax > ay ? ay : ax) * fastInverse(big), z2 = z * z;
    float a = z * (0.99997726f + z2 * (-0.33262347f + z2 * (0.19354346f + z2 * (-0.11643287f + z2 * (0.05265332f - z2 * 0.01172120f)))));
    if (ay > ax) a = kHalfTurn / 2 - a;
    if (x < 0) a = kHalfTurn - a;
    return y < 0 ? -a : a;
}

}  // namespace dash
