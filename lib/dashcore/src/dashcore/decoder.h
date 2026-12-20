#pragma once

#include <cstdint>

namespace dash {

// Byte order as used in DBC files: "@1" is Intel (little-endian), "@0" is Motorola (big-endian).
enum class ByteOrder : uint8_t { Intel, Motorola };

// Interpretation of the raw bits ("SIG_VALTYPE_" in a DBC). Float types only apply when
// the length matches (32 or 64 bits); otherwise the signal is decoded as an integer.
enum class ValueType : uint8_t { Integer, Float32, Float64 };

// Bit layout and scaling of one signal, with the same meaning as in a DBC file.
//
// startBit follows the DBC convention:
//  - Intel:    position of the least significant bit.
//  - Motorola: position of the most significant bit, using the "sawtooth" numbering
//              where bit 7 is the MSB of byte 0 and bit 8 is the LSB of byte 1.
struct SignalLayout {
    uint16_t startBit = 0;
    uint8_t length = 1;  // 1..64
    ByteOrder order = ByteOrder::Intel;
    bool isSigned = false;
    ValueType type = ValueType::Integer;
    double factor = 1.0;
    double offset = 0.0;
};

// The position after `pos` in a Motorola signal, from its most significant bit on: towards bit 0
// of the byte, then on at bit 7 of the next one.
constexpr int32_t nextMotorolaBit(int32_t pos) { return pos % 8 == 0 ? pos + 15 : pos - 1; }

// Extracts the raw (unscaled) bits of a signal. Returns false when the signal does not fit
// in a frame of `dlc` bytes or the layout is invalid; `raw` is then left unchanged.
// For signed signals the result is sign-extended to 64 bits.
bool extractRaw(const uint8_t* data, uint8_t dlc, const SignalLayout& layout, int64_t& raw);

// Same as extractRaw but returns the unsigned bit pattern without sign extension.
bool extractBits(const uint8_t* data, uint8_t dlc, const SignalLayout& layout, uint64_t& bits);

// Decodes the physical value: raw * factor + offset, where raw is the integer (signed or
// unsigned) or the IEEE 754 float the bits hold. Returns false when the signal does not
// fit in the frame, or when that float is not a number or infinite. Min/max from the DBC are deliberately not applied here: a "[0|0]" range
// means "not specified" and must never clamp values.
bool decodePhysical(const uint8_t* data, uint8_t dlc, const SignalLayout& layout, double& value);

// Highest bit position (in the 0..63 linear numbering, byte*8 + bit) a layout touches,
// plus one: the number of payload bits a frame needs for this signal. 0 if invalid.
uint16_t requiredBits(const SignalLayout& layout);

}  // namespace dash
