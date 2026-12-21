#pragma once

#include <cstdint>
#include <vector>

#include "light_shape.h"
#include "value_table.h"
#include "viewport.h"

// Shift lights along the edge of the screen. As the RPM rises they come on in pairs from the
// outside in, the last one at the top: green, then orange, then red. At the shift RPM all of
// them flash. display.json "shiftLight" has the shift RPM, how much of the edge they take and
// what they look like (see docs/profile-schema.md); the rest follows from it. The web page has
// the same rules in web/js/model/shift_light.js: test/fixtures/shift_lights.json ties them.

namespace dash {

// How much of the edge of the screen they take.
enum class ShiftShape : uint8_t {
    Top,   // an arc at the top; a row there on a rectangular screen
    Half,  // the upper half: from halfway down both sides up to the top
    Ring,  // all of it: from the bottom up along both sides to the top
};
const char* shiftShapeName(ShiftShape s);
bool shiftShapeFromName(const char* name, ShiftShape& out);

enum class ShiftStyle : uint8_t {
    Dots,
    Solid,  // a band along the edge, filled without gaps
};
const char* shiftStyleName(ShiftStyle s);
bool shiftStyleFromName(const char* name, ShiftStyle& out);

constexpr float kShiftStartFraction = 0.8f;   // the first pair comes on at 80 % of the shift RPM
constexpr uint32_t kShiftFlashHalfPeriodMs = 100;  // at the shift RPM: 0.1 s on, 0.1 s off
constexpr int kShiftRpmMin = 1000;
constexpr int kShiftRpmMax = 20000;
constexpr int kShiftRpmDefault = 6500;

struct ShiftLightConfig {
    bool enabled = false;
    int rpm = kShiftRpmDefault;  // kShiftRpmMin..kShiftRpmMax
    ShiftShape shape = ShiftShape::Top;
    ShiftStyle style = ShiftStyle::Dots;

    bool operator==(const ShiftLightConfig& o) const {
        return enabled == o.enabled && rpm == o.rpm && shape == o.shape && style == o.style;
    }
    bool operator!=(const ShiftLightConfig& o) const { return !(*this == o); }
};

// How many lights there are, from the left end over the top to the right end; one is in the middle.
constexpr int shiftLightCount(ShiftShape s) { return s == ShiftShape::Ring ? 45 : (s == ShiftShape::Half ? 23 : 11); }
// The steps they come on in: a pair each, and last the one in the middle.
constexpr int shiftSteps(ShiftShape s) { return (shiftLightCount(s) + 1) / 2; }

// The RPM at which step `step` of `steps` comes on: 1 (the outer pair) .. `steps` (the middle
// one), and `steps` + 1: the shift RPM itself, where everything flashes.
float shiftStepRpm(int shiftRpm, int step, int steps);
// The step that lights light `i` of `count`.
int shiftLightStep(int i, int count);
// The colour of that step, 0xRRGGBB: green for the first half, then orange, red for the last sixth.
uint32_t shiftStepColor(int step, int steps);

// Something to draw for light `light`: one for each, but two for a piece of a solid band around
// a corner of a rectangular screen, or in the middle of its top.
struct ShiftLamp {
    int light = 0;
    LightShape shape;
};
// Where the lights go on a screen. Dots keep two pixels free for the pixel shift; a solid band
// lies against the edge.
std::vector<ShiftLamp> shiftLamps(const ShiftLightConfig& cfg, const Viewport& vp);

// Follows the RPM: which lights are on. A step goes off only when the RPM has dropped a while
// (1/24 of the way from the first step to the shift RPM) below where it came on, so a needle on
// the edge does not make it flicker.
class ShiftLight {
public:
    void configure(const ShiftLightConfig& cfg);
    // Feeds the latest RPM. Missing or stale data, or switched off: everything off.
    void update(const ValueReading& rpm, uint32_t nowMs);
    // 0: off, 1..steps(): that many steps on, steps() + 1: at the shift RPM (flash).
    int level() const { return level_; }
    int steps() const { return shiftSteps(cfg_.shape); }
    bool flashing() const { return level_ > steps(); }
    // Whether light `i` is on, as of the last update. Every flash starts with all of them on, the
    // moment the shift RPM is reached.
    bool lit(int i) const;

private:
    int levelAt(float rpm) const;

    ShiftLightConfig cfg_;
    int level_ = 0;
    uint32_t flashMs_ = 0;  // how long it has been flashing
    uint32_t flashSinceMs_ = 0;
};

}  // namespace dash
