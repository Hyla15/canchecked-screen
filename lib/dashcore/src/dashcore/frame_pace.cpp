#include "frame_pace.h"

#include <algorithm>

#include "ms_time.h"

namespace dash {
namespace {

constexpr uint8_t kGoodWindows = 2;     // before a faster pace
constexpr uint8_t kMostWindows = 60;    // and at most, after paces that did not hold
constexpr uint32_t kLatePercent = 6;    // of a window: the pace does not hold
constexpr uint32_t kTooLongPercent = 2; // that the next pace may have

}  // namespace

constexpr uint8_t FramePace::kPeriods[];

void FramePace::startWindow(uint32_t nowMs) {
    windowMs_ = nowMs;
    updates_ = late_ = tooLong_ = 0;
}

void FramePace::begin(uint32_t nowMs) {
    pace_ = 0;
    good_ = 0;
    wait_ = kGoodWindows;
    failed_ = kPaces;
    startWindow(nowMs);
}

bool FramePace::updated(uint32_t nowMs, uint32_t tookUs) {
    ++updates_;
    if (tookUs > kPeriods[pace_] * 1000u) ++late_;
    if (pace_ < fastest_ && !fits(tookUs, pace_ + 1)) ++tooLong_;
    if (pace_ > fastest_) {
        pace_ = fastest_;
        good_ = 0;
        startWindow(nowMs);
        return true;
    }
    if (!msElapsed(nowMs, windowMs_, kWindowMs)) return false;

    const bool holds = late_ * 100 <= updates_ * kLatePercent;
    const bool roomForMore = pace_ < fastest_ && tooLong_ * 100 <= updates_ * kTooLongPercent;
    startWindow(nowMs);
    if (!holds) {
        good_ = 0;
        if (pace_ == 0) return false;
        failed_ = pace_--;
        wait_ = uint8_t(std::min<int>(kMostWindows, wait_ * 2));
        return true;
    }
    good_ = roomForMore ? uint8_t(std::min<int>(kMostWindows, good_ + 1)) : 0;
    // One that never failed is tried soon; the one that did has to wait longer each time.
    if (!roomForMore || good_ < (pace_ + 1 == failed_ ? wait_ : kGoodWindows)) return false;
    good_ = 0;
    ++pace_;
    return true;
}

}  // namespace dash
