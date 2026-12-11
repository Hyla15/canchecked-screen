#pragma once

#include <cstdint>

#include "decoder.h"

// The reverse of decoder.h: writing a signal into a frame. Only the bench simulator sends
// frames; the dashboard firmware never does. tools/can_encode.mjs is the same encoder in
// JavaScript, and test/fixtures/encode_vectors.json checks that both write the same bytes.
namespace dash {

// Writes the low `length` bits of `bits` into the signal's bit positions; the other bits of
// the frame stay as they are. Returns false when the signal does not fit in a frame of `dlc`
// bytes or the layout is invalid; the frame is then left unchanged.
bool insertBits(uint8_t* data, uint8_t dlc, const SignalLayout& layout, uint64_t bits);

// The bit pattern a physical value gets: raw = (value - offset) / factor, rounded to the
// nearest integer (halves upwards, as JavaScript's Math.round) and clamped to what the bits
// hold. Float32 and float64 signals get the IEEE 754 float of (value - offset) / factor.
// Returns false for an invalid layout, and for a value that has no integer (NaN, infinite,
// or a factor of 0) on an integer signal.
bool rawFromPhysical(const SignalLayout& layout, double value, uint64_t& bits);

// Writes the physical `value` of a signal into a frame: rawFromPhysical, then insertBits.
// Returns false, leaving the frame unchanged, when either of them does.
bool encodePhysical(uint8_t* data, uint8_t dlc, const SignalLayout& layout, double value);

}  // namespace dash
