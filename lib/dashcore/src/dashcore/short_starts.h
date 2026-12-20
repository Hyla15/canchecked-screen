#pragma once

#include <cstdint>

#include "crash_guard.h"

// A forgotten Wi-Fi password: switch the ignition off and on five times, each time on for less
// than ten seconds, and the sixth time leave it on. The screen then offers a new password
// (dash::WifiNotice). The firmware keeps the count in flash, as memory is lost without power.

namespace dash {

struct ShortStarts {
    static constexpr uint32_t kNeeded = 5;
    static constexpr uint32_t kShortMs = 10000;  // on for longer: the count goes back to 0

    // The starts in a row, this one included. Only a start after the power was off counts: a
    // restart by software, a crash or a dip (the starter motor) could be caused through the
    // network or by driving. Those leave the count as it was.
    static uint32_t countAfterReset(ResetCause cause, uint32_t stored) {
        return cause == ResetCause::PowerOn && stored < 250 ? stored + 1 : stored;
    }

    // Whether this start is the one after the short ones.
    static bool asks(ResetCause cause, uint32_t count) { return cause == ResetCause::PowerOn && count > kNeeded; }
};

}  // namespace dash
