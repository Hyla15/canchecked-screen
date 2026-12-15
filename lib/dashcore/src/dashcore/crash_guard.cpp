#include "crash_guard.h"

namespace dash {

uint32_t CrashGuard::countAfterReset(ResetCause cause, bool storedValid, uint32_t stored) {
    const uint32_t before = storedValid ? stored : 0;
    switch (cause) {
        case ResetCause::Crash: return before < 0xFFFFu ? before + 1 : before;
        case ResetCause::Brownout:
        case ResetCause::Other: return before;
        case ResetCause::PowerOn:
        case ResetCause::Software:
        case ResetCause::External: return 0;
    }
    return 0;
}

}  // namespace dash
