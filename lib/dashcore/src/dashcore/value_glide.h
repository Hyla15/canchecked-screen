#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "ms_time.h"
#include "value_table.h"

namespace dash {

// Lets a needle or a bar run to each new reading instead of jumping there: an ECU sends a value 10 to 50 times a
// second, and the screen shows more pictures than that. It moves in a straight line from where it is to the newest
// reading, in the time between two readings but in kMostMs at the most, so it is never further behind than that, never
// goes past what was measured and stands still when the value does. A value that comes in at least as often as the
// screen is updated is shown as it is. Only for what points: a number shows the reading.
class ValueGlide {
public:
    static constexpr uint32_t kMostMs = 80;

    void reset() { known_ = false; }

    // Puts where the meter is now in `r.value`; call it once per update. A value that is not fresh passes as it is, and
    // one that comes back shows at once.
    void feed(ValueReading& r, uint32_t nowMs) {
        if (r.state != ValueState::Fresh || !std::isfinite(r.value)) return reset();
        if (!known_) {
            known_ = true;
            from_ = to_ = r.value;
            atMs_ = r.atMs;
        } else if (r.atMs != atMs_) {
            from_ = place(nowMs);
            to_ = r.value;
            atMs_ = r.atMs;
            // Once for each reading: an update that comes late must not make it jump to the end, only to go back at the next.
            ms_ = r.periodMs <= msAge(nowMs, fedMs_) ? 0 : std::min(r.periodMs, kMostMs);
        }
        fedMs_ = nowMs;
        r.value = place(nowMs);
    }

private:
    float place(uint32_t nowMs) const {
        const uint32_t gone = msAge(nowMs, atMs_);
        return gone >= ms_ ? to_ : from_ + (to_ - from_) * (float(gone) / float(ms_));
    }

    bool known_ = false;
    float from_ = 0, to_ = 0;
    uint32_t atMs_ = 0;  // when `to_` was measured
    uint32_t ms_ = 0;    // that it takes to get there
    uint32_t fedMs_ = 0;
};

}  // namespace dash
