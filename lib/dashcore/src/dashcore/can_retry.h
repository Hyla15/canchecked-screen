#pragma once

// What the CAN task does when the CAN controller does not start (the driver refuses, the
// controller is still held by a node that could not be deleted): try again (dash::Retry), and as
// the last resort restart the board, but never in a loop.
//
// A silent bus (ignition off) is not a failure: this is only about the controller itself.

#include <cstdint>

#include "retry.h"

namespace dash {

class CanRetry : public Retry {
public:
    static constexpr uint32_t kRestartAfterMs = 30000;
    // After a board restart for CAN that was not followed by a working start, the next
    // restart waits this long: at most one restart for CAN per 10 minutes.
    static constexpr uint32_t kRestartAgainAfterMs = 600000;

    // `restartedForCan`: this start of the board was a restart for CAN, and CAN has not
    // worked since (kept by the firmware in RTC memory).
    explicit CanRetry(bool restartedForCan = false) : restartedForCan_(restartedForCan) {}

    void started() {  // a start worked: no restart is pending, and the restart memory is cleared
        Retry::started();
        restartedForCan_ = false;
    }

    bool restartedForCan() const { return restartedForCan_; }

    // Time to restart the board: the controller has failed for kRestartAfterMs (or
    // kRestartAgainAfterMs after a restart for CAN) since the first failure.
    bool restartDue(uint32_t nowMs) const {
        return failingFor(nowMs, restartedForCan_ ? kRestartAgainAfterMs : kRestartAfterMs);
    }

private:
    bool restartedForCan_ = false;
};

}  // namespace dash
