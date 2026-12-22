#include "retry.h"

#include "ms_time.h"

namespace dash {

void Retry::failed(uint32_t nowMs) {
    if (failures_ == 0) firstFailMs_ = nowMs;
    lastFailMs_ = nowMs;
    if (failures_ < 0xFFFFFFFFu) ++failures_;
}

uint32_t Retry::delayAfter(uint32_t n) {
    if (n <= 1) return 1000;
    if (n == 2) return 2000;
    if (n == 3) return 4000;
    return kRetryCapMs;
}

bool Retry::attemptDue(uint32_t nowMs) const {
    return failing() && msElapsed(nowMs, lastFailMs_, delayAfter(failures_));
}

bool Retry::failingFor(uint32_t nowMs, uint32_t ms) const {
    return failing() && msElapsed(nowMs, firstFailMs_, ms);
}

}  // namespace dash
