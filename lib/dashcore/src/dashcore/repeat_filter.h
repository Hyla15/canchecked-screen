#pragma once

#include <cstdint>
#include <cstring>

#include "can_frame.h"
#include "ms_time.h"

namespace dash {

// Tells a new frame from the same one that is sent again, while the dashboard only listens (dash::BusGuard).
//
// With only the ECU and the dashboard on the bus nobody acknowledges then, so the ECU's controller sends the same frame
// over and over, as fast as the bus allows, with the data of the moment it first tried: that can be minutes ago. Each of
// them arrives whole, and would make that old value look like one of now. A bus on which another node acknowledges does not do this:
// there the frames of the other messages come in between.
//
// With a contact that rattles some of them get lost, and the same frame comes after a longer time. That looks like the only message of
// a quiet ECU, with the same data as last time. Which of the two it is, the errors tell: whoever asks has to say it.
class RepeatFilter {
public:
    // Two of them follow each other in 1.5 ms at the most (125 kbit/s, the longest frame), and the stamps are whole ms.
    static constexpr uint32_t kGapMs = 3;
    // After this many in a row there is no doubt, and a pause in which the dashboard itself did not listen (it writes to its
    // storage) does not make the next one new.
    static constexpr uint32_t kSure = 5;
    static constexpr uint32_t kPauseMs = 1000;

    // For every frame that comes in while the dashboard only listens. False: it is the one before it again. `quiet`: there
    // are no errors on the bus, or somebody acknowledges, so the same frame after a longer time is a new one.
    bool isNew(const CanFrame& f, bool quiet = true) {
        const bool same = any_ && f.id == last_.id && f.extended == last_.extended && f.rtr == last_.rtr && f.dlc == last_.dlc &&
                          std::memcmp(f.data, last_.data, sizeof f.data) == 0;
        const bool again = same && !msElapsed(f.timestampMs, last_.timestampMs, (repeats_ >= kSure || !quiet ? kPauseMs : kGapMs) + 1);
        repeats_ = !again ? 0 : repeats_ < kSure ? repeats_ + 1 : kSure;
        last_ = f;
        any_ = true;
        return !again;
    }
    // Frames are acknowledged now, so all of them are new.
    void reset() { *this = RepeatFilter{}; }

private:
    CanFrame last_;
    bool any_ = false;
    uint32_t repeats_ = 0;
};

}  // namespace dash
