#include "hot_dimmer.h"

#include <algorithm>
#include <cmath>

#include "ms_time.h"

namespace dash {
namespace {

constexpr float kDarkest = 0.3f;         // of the chosen brightness
constexpr int kDarkestLevel = 40;        // of 255: can still be read by day
constexpr float kDarkerPerMs = 1 / 60000.0f;     // from full to dark in 40 s or so: nobody sees it move
constexpr float kBrighterPerMs = 1 / 120000.0f;

}  // namespace

void HotDimmer::update(const HotConfig& cfg, float tempC, uint32_t nowMs) {
    const uint32_t passed = started_ ? std::min<uint32_t>(msAge(nowMs, lastMs_), 1000) : 0;
    lastMs_ = nowMs;
    if (!cfg.enabled) {  // as if it were not there
        *this = HotDimmer{};
        return;
    }
    const bool known = std::isfinite(tempC);
    const Way asks = !known || tempC < float(cfg.limitC) - kMarginC ? Way::Brighter
                     : tempC >= float(cfg.limitC)                   ? Way::Darker
                                                                    : Way::Stay;
    if (!started_ || asks != seen_) {
        seen_ = asks;
        seenMs_ = nowMs;
        started_ = true;
    }
    if (msElapsed(nowMs, seenMs_, kSettleMs)) {
        way_ = seen_;
        seenMs_ = nowMs - kSettleMs;  // also after weeks (ms_time.h)
    }
    if (way_ == Way::Darker) share_ = std::max(kDarkest, share_ - float(passed) * kDarkerPerMs);
    if (way_ == Way::Brighter) share_ = std::min(1.0f, share_ + float(passed) * kBrighterPerMs);
}

uint8_t HotDimmer::brightness(uint8_t chosen) const {
    const int dark = int(std::lround(float(chosen) * share_));
    return uint8_t(std::min<int>(chosen, std::max(dark, kDarkestLevel)));
}

bool HotNotice::shows(bool dimmed, uint32_t nowMs) {
    if (dimmed && !dimmed_) {
        first_ = true;
        sinceMs_ = nowMs;
    }
    dimmed_ = dimmed;
    if (!dimmed) return false;
    if (msElapsed(nowMs, sinceMs_, kEveryMs)) {
        first_ = false;
        sinceMs_ = nowMs;
    }
    return !msElapsed(nowMs, sinceMs_, first_ ? kFirstMs : kAgainMs);
}

}  // namespace dash
