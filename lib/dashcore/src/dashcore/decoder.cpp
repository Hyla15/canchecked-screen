#include "decoder.h"

#include <cstring>

namespace dash {
namespace {

constexpr uint16_t kMaxBits = 64;  // classic CAN: 8 bytes

inline bool bitAt(const uint8_t* data, uint16_t pos) {
    return (data[pos >> 3] >> (pos & 7)) & 1u;
}

// Walks the bit positions of a signal from MSB to LSB (Motorola) or LSB to MSB (Intel)
// and reports the highest linear position touched. Returns false for an invalid layout.
bool scanPositions(const SignalLayout& l, uint16_t& maxPos) {
    if (l.length == 0 || l.length > 64 || l.startBit >= kMaxBits) return false;
    if (l.order == ByteOrder::Intel) {
        uint32_t last = uint32_t(l.startBit) + l.length - 1;
        if (last >= kMaxBits) return false;
        maxPos = uint16_t(last);
        return true;
    }
    // Motorola: start at the MSB, move towards bit 0 of the byte, then continue at bit 7
    // of the next byte.
    int32_t pos = l.startBit;
    maxPos = 0;
    for (uint8_t k = 0; k < l.length; ++k) {
        if (pos < 0 || pos >= int32_t(kMaxBits)) return false;
        if (uint16_t(pos) > maxPos) maxPos = uint16_t(pos);
        pos = (pos % 8 == 0) ? pos + 15 : pos - 1;
    }
    return true;
}

}  // namespace

uint16_t requiredBits(const SignalLayout& layout) {
    uint16_t maxPos = 0;
    if (!scanPositions(layout, maxPos)) return 0;
    return uint16_t(maxPos + 1);
}

bool extractBits(const uint8_t* data, uint8_t dlc, const SignalLayout& l, uint64_t& bits) {
    if (data == nullptr || dlc > 8) return false;
    uint16_t maxPos = 0;
    if (!scanPositions(l, maxPos)) return false;
    if (maxPos >= uint16_t(dlc) * 8u) return false;  // frame too short for this signal

    uint64_t out = 0;
    if (l.order == ByteOrder::Intel) {
        for (uint8_t k = 0; k < l.length; ++k) {
            if (bitAt(data, uint16_t(l.startBit + k))) out |= (uint64_t(1) << k);
        }
    } else {
        int32_t pos = l.startBit;
        for (uint8_t k = 0; k < l.length; ++k) {
            out = (out << 1) | (bitAt(data, uint16_t(pos)) ? 1u : 0u);
            pos = (pos % 8 == 0) ? pos + 15 : pos - 1;
        }
    }
    bits = out;
    return true;
}

bool extractRaw(const uint8_t* data, uint8_t dlc, const SignalLayout& l, int64_t& raw) {
    uint64_t bits = 0;
    if (!extractBits(data, dlc, l, bits)) return false;
    if (l.isSigned && l.length < 64 && (bits & (uint64_t(1) << (l.length - 1)))) {
        bits |= ~uint64_t(0) << l.length;  // sign-extend
    }
    raw = static_cast<int64_t>(bits);
    return true;
}

bool decodePhysical(const uint8_t* data, uint8_t dlc, const SignalLayout& l, double& value) {
    if (l.type == ValueType::Float32 && l.length == 32) {
        uint64_t bits = 0;
        if (!extractBits(data, dlc, l, bits)) return false;
        uint32_t b32 = uint32_t(bits);
        float f = 0;
        std::memcpy(&f, &b32, sizeof f);
        value = double(f) * l.factor + l.offset;
        return true;
    }
    if (l.type == ValueType::Float64 && l.length == 64) {
        uint64_t bits = 0;
        if (!extractBits(data, dlc, l, bits)) return false;
        double d = 0;
        std::memcpy(&d, &bits, sizeof d);
        value = d * l.factor + l.offset;
        return true;
    }
    if (l.isSigned) {
        int64_t raw = 0;
        if (!extractRaw(data, dlc, l, raw)) return false;
        value = double(raw) * l.factor + l.offset;
    } else {
        uint64_t bits = 0;
        if (!extractBits(data, dlc, l, bits)) return false;
        value = double(bits) * l.factor + l.offset;
    }
    return true;
}

}  // namespace dash
