#include "can_retry.h"

#include "ms_time.h"

namespace dash {

void CanRetry::failed(uint32_t nowMs) {
    if (failures_ == 0) firstFailMs_ = nowMs;
    lastFailMs_ = nowMs;
    if (failures_ < 0xFFFFFFFFu) ++failures_;
}

void CanRetry::started() {
    failures_ = 0;
    restartedForCan_ = false;
}

uint32_t CanRetry::delayAfter(uint32_t n) {
    if (n <= 1) return 1000;
    if (n == 2) return 2000;
    if (n == 3) return 4000;
    return kRetryCapMs;
}

bool CanRetry::attemptDue(uint32_t nowMs) const {
    return failing() && msElapsed(nowMs, lastFailMs_, delayAfter(failures_));
}

bool CanRetry::restartDue(uint32_t nowMs) const {
    return failing() && msElapsed(nowMs, firstFailMs_, restartedForCan_ ? kRestartAgainAfterMs : kRestartAfterMs);
}

}  // namespace dash
