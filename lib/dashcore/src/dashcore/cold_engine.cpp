#include "cold_engine.h"

#include <algorithm>
#include <cmath>

#include "ms_time.h"

namespace dash {

ShiftLightConfig coldShiftLight(const ShiftLightConfig& usual, const ColdEngineConfig& cold) {
    ShiftLightConfig out = usual;
    out.rpm = usual.enabled ? std::min(usual.rpm, cold.rpm) : cold.rpm;
    out.enabled = true;
    return out;
}

void ColdEngine::configure(const ColdEngineConfig& cfg, uint32_t source) {
    if (cfg.on() != cfg_.on() || cfg.key != cfg_.key || cfg.below != cfg_.below || source != source_) reset();
    cfg_ = cfg;
    source_ = source;
}

void ColdEngine::reset() { known_ = cold_ = present_ = changing_ = false; }

void ColdEngine::update(const ValueReading& temperature, uint32_t nowMs) {
    present_ = cfg_.on() && temperature.state == ValueState::Fresh && std::isfinite(temperature.value);
    if (!present_) {
        changing_ = false;
        return;
    }
    const bool now = temperature.value < (known_ && !cold_ ? cfg_.below - kColdMargin : cfg_.below);
    if (now == cold_ || !known_) {
        cold_ = now;
        known_ = true;
        changing_ = false;
        return;
    }
    if (!changing_) {
        changing_ = true;
        sinceMs_ = nowMs;
    }
    if (msAge(nowMs, sinceMs_) < kColdSettleMs) return;
    cold_ = now;
    changing_ = false;
}

}  // namespace dash
