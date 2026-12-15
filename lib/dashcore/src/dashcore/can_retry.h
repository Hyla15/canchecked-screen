#pragma once

// What the CAN task does when the CAN controller does not start (the driver refuses, the
// controller is still held by a node that could not be deleted): try again, sooner at first,
// and as the last resort restart the board, but never in a loop.
//
// A silent bus (ignition off) is not a failure: this is only about the controller itself.

#include <cstdint>

namespace dash {

class CanRetry {
public:
    static constexpr uint32_t kRetryCapMs = 10000;  // attempts after 1, 2, 4 s, then every 10 s
    static constexpr uint32_t kRestartAfterMs = 30000;
    // After a board restart for CAN that was not followed by a working start, the next
    // restart waits this long: at most one restart for CAN per 10 minutes.
    static constexpr uint32_t kRestartAgainAfterMs = 600000;

    // `restartedForCan`: this start of the board was a restart for CAN, and CAN has not
    // worked since (kept by the firmware in RTC memory).
    explicit CanRetry(bool restartedForCan = false) : restartedForCan_(restartedForCan) {}

    void failed(uint32_t nowMs);
    void started();  // a start worked: no restart is pending, and the restart memory is cleared

    bool failing() const { return failures_ != 0; }
    uint32_t failures() const { return failures_; }
    bool restartedForCan() const { return restartedForCan_; }

    // Time for the next attempt to start the controller.
    bool attemptDue(uint32_t nowMs) const;
    // Time to restart the board: the controller has failed for kRestartAfterMs (or
    // kRestartAgainAfterMs after a restart for CAN) since the first failure.
    bool restartDue(uint32_t nowMs) const;

    // How long after failure number `n` (1, 2, ...) the next attempt comes.
    static uint32_t delayAfter(uint32_t n);

private:
    uint32_t failures_ = 0;
    uint32_t firstFailMs_ = 0;
    uint32_t lastFailMs_ = 0;
    bool restartedForCan_ = false;
};

}  // namespace dash
