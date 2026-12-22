#pragma once

#include <cmath>
#include <cstdint>

#include "gauge.h"
#include "ms_time.h"
#include "value_table.h"

// The needles that swing once at the start (display.json "startup".sweep): from where they are to the
// end of their scale and back, in about a second. Only what points: a number shows what its value is.
// Whether it may begin, and what ends it early, is up to the display task and the layout engine.

namespace dash {

class NeedleSweep {
public:
    static constexpr uint32_t kMs = 1100;

    // It begins with the next share(): building the page before that can take longer than all of it.
    void arm() { state_ = State::Armed; }
    void stop() { state_ = State::Off; }
    bool on() const { return state_ != State::Off; }

    // How far everything is on its way to the end of its scale: from 0 to 1 and back, slower at its ends.
    float share(uint32_t nowMs) {
        if (state_ == State::Off) return 0;
        if (state_ == State::Armed) {
            state_ = State::Running;
            startMs_ = nowMs;
        }
        const uint32_t t = msSince(nowMs, startMs_) > 0 ? uint32_t(msSince(nowMs, startMs_)) : 0;
        if (t >= kMs) {
            stop();
            return 0;
        }
        return (1.0f - std::cos(float(t) / float(kMs) * 2.0f * 3.14159265f)) / 2.0f;
    }

private:
    enum class State : uint8_t { Off, Armed, Running };
    State state_ = State::Off;
    uint32_t startMs_ = 0;
};

// Moves what a meter shows a `share` of the way from where it is to the end of `scale`. Without a fresh
// value it is at `rest` (0..1), where the meter is empty.
inline void sweepMeter(ValueReading& meter, const GaugeScale& scale, float share, float rest) {
    if (share <= 0) return;
    const float from = meter.state == ValueState::Fresh ? gaugeFraction(meter.value, scale) : rest;
    meter.state = ValueState::Fresh;
    meter.value = scale.min + (from + (1 - from) * share) * (scale.max - scale.min);
}

}  // namespace dash
