#include "encoder.h"

#include <cmath>
#include <cstring>

namespace dash {
namespace {

inline uint64_t lowMask(uint8_t length) {
    return length >= 64 ? ~uint64_t(0) : (uint64_t(1) << length) - 1;
}

inline void setBit(uint8_t* data, uint16_t pos, bool on) {
    const uint8_t m = uint8_t(1u << (pos & 7));
    data[pos >> 3] = on ? uint8_t(data[pos >> 3] | m) : uint8_t(data[pos >> 3] & ~m);
}

// Math.round: the nearest integer, halves towards +infinity. floor(x + 0.5) is not the
// same for 0.49999999999999994, where x + 0.5 rounds up to 1.
double roundHalfUp(double x) {
    const double f = std::floor(x);
    return (x - f >= 0.5) ? f + 1.0 : f;
}

}  // namespace

bool insertBits(uint8_t* data, uint8_t dlc, const SignalLayout& l, uint64_t bits) {
    if (data == nullptr || dlc > 8) return false;
    const uint16_t need = requiredBits(l);  // 0 for an invalid layout
    if (need == 0 || need > uint16_t(dlc) * 8u) return false;

    if (l.order == ByteOrder::Intel) {
        for (uint8_t k = 0; k < l.length; ++k) setBit(data, uint16_t(l.startBit + k), (bits >> k) & 1u);
        return true;
    }
    // Motorola: the start bit is the MSB; walk towards bit 0 of the byte, then on at bit 7
    // of the next byte (as the decoder reads it).
    int32_t pos = l.startBit;
    for (uint8_t k = 0; k < l.length; ++k) {
        setBit(data, uint16_t(pos), (bits >> (l.length - 1 - k)) & 1u);
        pos = (pos % 8 == 0) ? pos + 15 : pos - 1;
    }
    return true;
}

bool rawFromPhysical(const SignalLayout& l, double value, uint64_t& bits) {
    if (l.length == 0 || l.length > 64) return false;
    const double scaled = (value - l.offset) / l.factor;

    if (l.type == ValueType::Float32 && l.length == 32) {
        const float f = float(scaled);
        uint32_t b32 = 0;
        std::memcpy(&b32, &f, sizeof b32);
        bits = b32;
        return true;
    }
    if (l.type == ValueType::Float64 && l.length == 64) {
        std::memcpy(&bits, &scaled, sizeof bits);
        return true;
    }
    if (!std::isfinite(scaled)) return false;

    // Clamp while still a double: the limits are powers of two, so the comparisons are exact.
    const double r = roundHalfUp(scaled);
    if (l.isSigned) {
        const double half = std::ldexp(1.0, l.length - 1);  // 2^(n-1)
        const uint64_t minBits = ~uint64_t(0) << (l.length - 1);  // -2^(n-1), two's complement
        uint64_t v;
        if (r < -half) v = minBits;
        else if (r >= half) v = ~minBits;  // 2^(n-1) - 1
        else v = uint64_t(int64_t(r));
        bits = v & lowMask(l.length);
    } else {
        const double limit = std::ldexp(1.0, l.length);  // 2^n
        if (r < 0) bits = 0;
        else if (r >= limit) bits = lowMask(l.length);
        else bits = uint64_t(r);
    }
    return true;
}

bool encodePhysical(uint8_t* data, uint8_t dlc, const SignalLayout& l, double value) {
    uint64_t bits = 0;
    if (!rawFromPhysical(l, value, bits)) return false;
    return insertBits(data, dlc, l, bits);
}

}  // namespace dash
