#include "bus_guard.h"

#include "ms_time.h"

namespace dash {
namespace {

constexpr uint32_t kLookBackMask = (1u << BusGuard::kLookBackSeconds) - 1;

// At least `permille` of the frames went wrong.
bool atLeast(uint32_t errors, uint32_t frames, uint32_t permille) {
    return errors > 0 && uint64_t(errors) * 1000 >= uint64_t(permille) * (uint64_t(frames) + errors);
}

int seconds(uint32_t history) {
    int n = 0;
    for (; history != 0; history &= history - 1) ++n;
    return n;
}

}  // namespace

uint32_t BusGuard::waitAfter(uint32_t n) {
    if (n <= 1) return 2000;
    if (n == 2) return 10000;
    if (n == 3) return 30000;
    if (n == 4) return 60000;
    return 300000;
}

void BusGuard::enter(Mode mode, uint32_t nowMs) {
    mode_ = mode;
    sinceMs_ = nowMs;
    quiet_ = 0;
    bad_ = 0;
    severe_ = 0;
}

uint32_t BusGuard::waitLeftMs(uint32_t nowMs) const {
    if (!trouble() || !acknowledges_) return 0;
    const uint32_t wait = waitAfter(troubles_);
    return msElapsed(nowMs, sinceMs_, wait) ? 0 : wait - msAge(nowMs, sinceMs_);
}

BusGuard::Change BusGuard::window(uint32_t nowMs, uint32_t frames, uint32_t errors) {
    const bool quiet = frames > 0 && (errors == 0 || !atLeast(errors, frames, kQuietPermille));
    quiet_ = quiet ? quiet_ + 1 : 0;

    if (mode_ == Mode::Trouble) {
        if (quiet_ < kQuietSeconds || waitLeftMs(nowMs) > 0) return Change::None;
        enter(Mode::Normal, nowMs);
        return Change::Back;
    }

    if (mode_ == Mode::Normal && msElapsed(nowMs, sinceMs_, kForgetAfterMs)) {
        troubles_ = 0;
        sinceMs_ = nowMs;  // so that it stays within the reach of msElapsed
    }
    bad_ = ((bad_ << 1) | uint32_t(atLeast(errors, frames, kBadPermille))) & kLookBackMask;
    severe_ = ((severe_ << 1) | uint32_t(atLeast(errors, frames, kSeverePermille))) & kLookBackMask;
    const bool noFrames = frames == 0 && errors >= kNoFrameErrors;
    if (noFrames || seconds(bad_) >= kBadSeconds || seconds(severe_) >= kSevereSeconds) {
        reason_ = noFrames ? Reason::NoFrames : Reason::ManyErrors;
        if (troubles_ < 0xFFFFFFFFu) ++troubles_;
        enter(Mode::Trouble, nowMs);
        return Change::Trouble;
    }
    if (mode_ == Mode::Checking && frames > 0 && errors == 0) {
        enter(Mode::Normal, nowMs);
        return Change::Checked;
    }
    return Change::None;
}

void BusGuard::detected(uint32_t nowMs, bool otherBitrate) {
    // In trouble at the same bitrate the frames were clean before too: the wait goes on.
    if (mode_ == Mode::Checking || (mode_ == Mode::Trouble && otherBitrate)) enter(Mode::Normal, nowMs);
}

}  // namespace dash
