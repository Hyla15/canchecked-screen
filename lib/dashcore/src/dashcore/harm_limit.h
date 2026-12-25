#pragma once

#include <cstdint>

namespace dash {

// How far the dashboard can have brought the ECU towards bus-off, with a bad contact of its own: every frame that it reads wrong
// it answers with an error frame, which destroys that frame for everybody. dash::BusGuard looks at seconds; that is too
// late for the worst contacts. On the bench one that opened and closed about every millisecond put the ECU's controller off the
// bus 12 to 17 times in five seconds (docs/hardening.md, finding 132).
//
// By the CAN standard the sender adds 8 to its error counter for each frame that is destroyed and takes off 1 for a good one; at 256 it is
// off the bus. A frame that nobody acknowledges adds 8 too, but not above 128. So whatever happened before, the counter is
// at most 135 and what is counted here.
//
// The count goes over kMost when the first frames after a pause go wrong again: 8 each time. From kHeavy on the dashboard only
// acknowledges again after a long time without any error (dash::BusGuard), as nothing brings the ECU's counter down while it does not.
//
// It is counted in the interrupt, so that the dashboard stops at once. An error that was not its own counts too: it cannot tell.
// Nor whose frame a good one was: a contact that is bad in step with the ECU's frames, between many of another device, is not covered.
class HarmLimit {
public:
    static constexpr uint32_t kPerError = 8;
    static constexpr uint32_t kMost = 64;
    static constexpr uint32_t kHeavy = 88;

    // Only while the dashboard acknowledges. True: it has to stop now.
    bool error() {
        count_ += kPerError;
        return count_ >= kMost;
    }
    void frame() {
        if (count_ > 0) --count_;
    }
    // While it does not, nothing changes: what the ECU's controller has counted stays as it is without an acknowledge.
    uint32_t count() const { return count_; }

private:
    uint32_t count_ = 0;
};

}  // namespace dash
