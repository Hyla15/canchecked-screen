#pragma once

#include <cstdint>
#include <string>

#include "shift_light.h"
#include "value_table.h"

// While the engine is cold, the shift lights ask for a lower RPM, all in one colour (display.json
// "coldEngine", docs/profile-schema.md). Only the picture changes: nothing is sent to the ECU, and
// its limiter stays as it is. The web page has the same rules in web/js/model/cold_engine.js:
// test/fixtures/shift_lights.json ties them.

namespace dash {

constexpr float kColdBelowDefault = 70.0f;  // of the oil, in °C
constexpr int kColdRpmDefault = 4000;
constexpr uint32_t kColdColorDefault = 0x378ADD;
constexpr const char* kColdKeyDefault = "oil_temp";
constexpr float kColdMostBelow = 1000.0f;   // a limit is within -this to this

struct ColdEngineConfig {
    bool enabled = false;
    std::string key = kColdKeyDefault;  // the value that says how warm it is; empty: none, so it is off
    float below = kColdBelowDefault;    // cold under this, in that value's own unit
    int rpm = kColdRpmDefault;          // kShiftRpmMin..kShiftRpmMax
    uint32_t color = kColdColorDefault;  // 0xRRGGBB

    bool on() const { return enabled && !key.empty(); }
    bool operator==(const ColdEngineConfig& o) const {
        return enabled == o.enabled && key == o.key && below == o.below && rpm == o.rpm && color == o.color;
    }
    bool operator!=(const ColdEngineConfig& o) const { return !(*this == o); }
};

// The shift lights as they are while the engine is cold: where and how they look as always, but on
// also when they are off otherwise, and never later than they come then.
ShiftLightConfig coldShiftLight(const ShiftLightConfig& usual, const ColdEngineConfig& cold);

// Whether the engine is cold now. Warm from the limit on, and cold again only when it is
// kColdMargin under it, so a temperature around the limit does not switch the lights to and fro; and
// either only once it has been so for kColdSettleMs. The first temperature counts at once.
//
// Without a temperature it is not cold: the lights work as usual. What it was is remembered for
// when the temperature comes back.
class ColdEngine {
public:
    static constexpr float kColdMargin = 5.0f;
    static constexpr uint32_t kColdSettleMs = 1000;

    // `source`: which profile the temperature is of; with another one, or another value or limit, it
    // starts again.
    void configure(const ColdEngineConfig& cfg, uint32_t source);
    void reset();
    void update(const ValueReading& temperature, uint32_t nowMs);
    bool cold() const { return present_ && cold_; }

private:
    ColdEngineConfig cfg_;
    uint32_t source_ = 0;
    bool known_ = false;    // cold_ says something
    bool cold_ = false;
    bool present_ = false;  // there is a temperature now
    bool changing_ = false;
    uint32_t sinceMs_ = 0;
};

}  // namespace dash
