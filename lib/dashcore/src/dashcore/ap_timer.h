#pragma once

#include <cstdint>

#include "ms_time.h"

// When the dashboard's own Wi-Fi goes off by itself (ApMode::Timeout): some minutes after the start,
// but never within ten minutes of somebody needing it. A phone that falls asleep leaves the Wi-Fi for
// a moment, and must find it again.
namespace dash {

class ApTimer {
public:
    static constexpr uint32_t kAfterLastPhoneMs = 10 * 60 * 1000;

    void start(uint32_t nowMs) {
        startMs_ = nowMs;
        needed_ = false;
    }

    // Every round. `needed`: a phone is on it, or no phone has used the password yet that the dashboard
    // made for it.
    void update(uint32_t nowMs, bool needed) {
        if (!needed) return;
        needed_ = true;
        neededMs_ = nowMs;
    }

    // How long it stays on when nobody (else) comes; 0: it goes off now. `minutes`: after the start.
    uint32_t leftMs(uint32_t nowMs, uint16_t minutes) const {
        const uint32_t start = left(nowMs, startMs_, uint32_t(minutes) * 60000u);
        const uint32_t phone = needed_ ? left(nowMs, neededMs_, kAfterLastPhoneMs) : 0;
        return start > phone ? start : phone;
    }

private:
    static uint32_t left(uint32_t nowMs, uint32_t fromMs, uint32_t periodMs) {
        const uint32_t age = msAge(nowMs, fromMs);
        return age < periodMs ? periodMs - age : 0;
    }

    uint32_t startMs_ = 0;
    uint32_t neededMs_ = 0;  // the last time; counts when needed_
    bool needed_ = false;
};

}  // namespace dash
