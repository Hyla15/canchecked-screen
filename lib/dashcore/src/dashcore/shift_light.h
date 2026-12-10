#pragma once

#include <cstdint>
#include <vector>

#include "value_table.h"
#include "viewport.h"

// Shift lights: eleven dots along the top edge of the screen. As the RPM rises they come
// on from the outside in, in pairs: three pairs of green, two pairs of orange, and last the
// red one in the middle. At the shift RPM all of them flash. Only the shift RPM is set
// (display.json "shiftLight", see docs/profile-schema.md); the rest follows from it.

namespace dash {

constexpr int kShiftDots = 11;
constexpr int kShiftSteps = 6;                // 3 green pairs, 2 orange pairs, the red one
constexpr float kShiftStartFraction = 0.8f;   // the first pair comes on at 80 % of the shift RPM
constexpr uint32_t kShiftFlashHalfPeriodMs = 100;  // at the shift RPM: 0.1 s on, 0.1 s off
constexpr int kShiftRpmMin = 1000;
constexpr int kShiftRpmMax = 20000;
constexpr int kShiftRpmDefault = 6500;

struct ShiftLightConfig {
    bool enabled = false;
    int rpm = kShiftRpmDefault;  // kShiftRpmMin..kShiftRpmMax

    bool operator==(const ShiftLightConfig& o) const { return enabled == o.enabled && rpm == o.rpm; }
    bool operator!=(const ShiftLightConfig& o) const { return !(*this == o); }
};

// The RPM at which step `step` comes on: 1 (outer green pair) .. kShiftSteps (red), and
// kShiftSteps + 1: the shift RPM itself, where everything flashes.
float shiftStepRpm(int shiftRpm, int step);

// The step that lights dot `i` (0..kShiftDots-1, left to right).
int shiftDotStep(int i);
// Colour of dot `i`, 0xRRGGBB.
uint32_t shiftDotColor(int i);

// Whether dot `i` is on at `level` (see ShiftLight::level), in the on or off half of the flash.
inline bool shiftDotLit(int i, int level, bool flashOn) {
    if (level > kShiftSteps) return flashOn;
    return shiftDotStep(i) <= level;
}

inline bool shiftFlashOn(uint32_t nowMs) { return (nowMs / kShiftFlashHalfPeriodMs) % 2 == 0; }

// A dot: centre and radius in logical screen pixels.
struct ShiftDot {
    int16_t x = 0;
    int16_t y = 0;
    int16_t r = 0;
};

// Where the dots go, left to right: along the edge at the top of a round screen (the middle
// one at the top), in a row along the top edge of a rectangular one. Two pixels stay free
// for the pixel shift.
std::vector<ShiftDot> shiftLightDots(const Viewport& vp);

// The area drawn for a dot: a square around it, even-aligned (AMOLED windows). All dots of
// a screen get squares of the same size.
Rect shiftDotRect(const ShiftDot& d);

// Follows the RPM: which steps are on. A step goes off only when the RPM has dropped a
// quarter step below where it came on, so a needle on the edge does not make it flicker.
class ShiftLight {
public:
    void configure(const ShiftLightConfig& cfg);
    // Feeds the latest RPM. Missing or stale data, or switched off: everything off.
    void update(const ValueReading& rpm);
    // 0: off, 1..kShiftSteps: that many steps on, kShiftSteps + 1: at the shift RPM (flash).
    int level() const { return level_; }

private:
    int levelAt(float rpm) const;

    ShiftLightConfig cfg_;
    int level_ = 0;
};

}  // namespace dash
