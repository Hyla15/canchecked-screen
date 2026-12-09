#pragma once

#include <cstdint>
#include <string>

namespace dash {

// Unit as shown on screen for a unit string from a DBC: "deg C" -> "°C", "kph" -> "km/h",
// "deg" -> "°". Unknown units are returned unchanged (trimmed).
std::string displayUnit(const std::string& dbcUnit);

// Default number of decimals for a signal with this factor: 1 -> 0, 0.1 -> 1, 0.05 -> 2,
// 0.008 -> 3. At most 3.
uint8_t decimalsForFactor(double factor);

// Affine conversion applied after decoding: value * scale + offset. All conversions the
// dashboard needs (K -> °C, °F -> °C, psi -> kPa, lambda -> AFR) are affine.
struct Conversion {
    double scale = 1.0;
    double offset = 0.0;
    bool isIdentity() const { return scale == 1.0 && offset == 0.0; }
    double apply(double v) const { return v * scale + offset; }
};

}  // namespace dash
