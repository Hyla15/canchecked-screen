#pragma once

#include <cstdint>
#include <vector>

#include "gauge_look.h"

// A colour that goes along with a value (display.json values[].gradient): from two to four points,
// each a value with its colour, and tints between them. For the number, the meter (needle, arc, blocks
// or bar) or both. An alert's colour always comes first. The web page has the same in
// web/js/model/gradient.js; examples in test/fixtures/gradients.json.

namespace dash {

struct Conversion;

enum class GradientOn : uint8_t { Both, Number, Meter };
const char* gradientOnName(GradientOn on);
bool gradientOnFromName(const char* name, GradientOn& out);

struct GradientPoint {
    float at = 0;        // in the channel's own unit
    uint32_t color = 0;  // 0xRRGGBB

    bool operator==(const GradientPoint& o) const { return at == o.at && color == o.color; }
};

constexpr size_t kMinGradientPoints = 2;
constexpr size_t kMaxGradientPoints = 4;
// Tints from one point to the next. Each time the colour is another one, the whole number or meter is
// drawn again; with more of them that would be with nearly every reading.
constexpr int kGradientSteps = 16;

struct ValueGradient {
    GradientOn on = GradientOn::Both;
    std::vector<GradientPoint> points;  // from low to high; none: no gradient

    bool empty() const { return points.empty(); }
    bool operator==(const ValueGradient& o) const { return on == o.on && points == o.points; }

    // The colour at `value`; kNoColor without points, or for what is no number.
    uint32_t at(float value) const;
    uint32_t forNumber(float value) const { return on == GradientOn::Meter ? kNoColor : at(value); }
    uint32_t forMeter(float value) const { return on == GradientOn::Number ? kNoColor : at(value); }
    // Every colour that it can give.
    void colors(std::vector<uint32_t>& out) const;
    // The same for a value in the unit that it is shown in.
    ValueGradient shown(const Conversion& to) const;
};

// A tint as it can be seen on what lies behind it: `alertBehind` (ValueColors), or else the face of the
// dial, unless that is mostly see-through. kNoColor: no tint, or nothing behind it.
uint32_t visibleTint(uint32_t tint, uint32_t alertBehind, uint32_t face, uint8_t faceOpacity);

// Puts the points in order, and takes out what cannot be used: more than there may be, and all of them
// when fewer than two different ones are left.
void tidyGradient(ValueGradient& g);

}  // namespace dash
