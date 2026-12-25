#pragma once

#include <cstdint>

#include "ms_time.h"

namespace dash {

// Whether the values stay away because of trouble on the CAN bus, and not because the bus is silent: errors come in, or the ECU
// repeats an old frame as the dashboard only listens for a while (dash::BusGuard). That is no alarm ("No CAN data" is for a
// silent bus, dash::SignalWatch), and a short one is not worth a word: only after kSayAfterMs without values the screen says so.
class HeldUp {
public:
    static constexpr uint32_t kSayAfterMs = 3000;
    // Nothing at all for this long: the bus is silent.
    static constexpr uint32_t kSilentMs = 500;
    // This share of the frames goes wrong: a message that does not come may be one of those.
    static constexpr uint32_t kRoughPermille = 100;

    // What happened since the last look.
    struct Seen {
        uint32_t fresh = 0;    // new frames
        uint32_t repeats = 0;  // the same frame again, in trouble
        uint32_t errors = 0;
        bool moves = false;    // the line went up and down, or frames came in that were not used (the bitrate detection)
    };

    // About every 100 ms.
    void look(uint32_t nowMs, const Seen& s) {
        rough_ = s.errors > 0 && uint64_t(s.errors) * 1000 >= uint64_t(kRoughPermille) * (uint64_t(s.errors) + s.fresh + s.repeats);
        // A new frame between the repeated ones is of the one message that the ECU keeps up to date: the others stay away.
        if (s.repeats > 0 || (s.fresh == 0 && (s.errors > 0 || s.moves))) {
            if (!held_) sinceMs_ = nowMs;
            held_ = true;
            seenMs_ = nowMs;
        } else if (s.fresh > 0 || msElapsed(nowMs, seenMs_, kSilentMs)) {
            held_ = false;
        }
        if (held_ && msElapsed(nowMs, sinceMs_, kSayAfterMs)) long_ = true;
        if (!held_) long_ = false;
    }

    // That a signal does not come in says nothing now.
    bool excuse() const { return held_ || rough_; }
    // No values for so long that the driver is told why.
    bool say() const { return long_; }

private:
    bool held_ = false, rough_ = false, long_ = false;
    uint32_t sinceMs_ = 0;  // held_
    uint32_t seenMs_ = 0;   // the last time that something happened on the bus
};

}  // namespace dash
