#pragma once

#include <cstdint>

#include "ms_time.h"

namespace dash {

// Keeps the pace of an animation that is drawn by a loop with a period of its own (the screen
// updates every 33 ms, a GIF has frames of 20 ms to 1 s).
class AnimClock {
public:
    // The first step is due one `stepMs` after `nowMs`.
    void start(uint32_t nowMs, uint16_t stepMs) {
        stepMs_ = stepMs > 0 ? stepMs : 1;
        dueMs_ = nowMs + stepMs_;
    }

    // Stands still: the next step is due a whole step after the last hold().
    void hold(uint32_t nowMs) { dueMs_ = nowMs + stepMs_; }

    // How many steps to go forward now; 0: none is due. More than one when the loop is slower
    // than the steps or was held up, so the animation keeps its speed. A step counts as due
    // up to `earlyMs` before its time (half the loop's period: the update nearest to it),
    // because one that is as long as the loop would otherwise be missed by a millisecond.
    uint32_t advance(uint32_t nowMs, uint16_t earlyMs) {
        const int32_t late = msSince(nowMs, dueMs_) + earlyMs;
        if (late < 0) return 0;
        const uint32_t steps = 1 + uint32_t(late) / stepMs_;
        dueMs_ += steps * stepMs_;
        return steps;
    }

private:
    uint32_t dueMs_ = 0;
    uint16_t stepMs_ = 1;
};

}  // namespace dash
