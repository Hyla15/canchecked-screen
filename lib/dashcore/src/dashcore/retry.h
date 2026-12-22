#pragma once

// When to try again to start a part of the board that did not start (the CAN controller, the
// screen), while the rest goes on: soon at first, then less often, for as long as it takes.

#include <cstdint>

namespace dash {

class Retry {
public:
    static constexpr uint32_t kRetryCapMs = 10000;  // attempts after 1, 2, 4 s, then every 10 s

    void failed(uint32_t nowMs);
    void started() { failures_ = 0; }  // a start worked

    bool failing() const { return failures_ != 0; }
    uint32_t failures() const { return failures_; }  // in a row

    // Time for the next attempt.
    bool attemptDue(uint32_t nowMs) const;
    // Whether every start has failed for this long, from the first failure.
    bool failingFor(uint32_t nowMs, uint32_t ms) const;
    // Whether this failure is one to log: the first four, then one in 30 (not every 10 s for hours).
    bool worthALine() const { return failures_ <= 4 || failures_ % 30 == 0; }

    // How long after failure number `n` (1, 2, ...) the next attempt comes.
    static uint32_t delayAfter(uint32_t n);

private:
    uint32_t failures_ = 0;
    uint32_t firstFailMs_ = 0;
    uint32_t lastFailMs_ = 0;
};

}  // namespace dash
