#pragma once

#include <cstddef>
#include <cstdint>

namespace dash {

// How often the screen is updated: as often as the page can keep up, at one of a few steady paces. Even goes before
// high: a pace is only taken when nearly every update fits well within it, it is given up as soon as they do not, and
// a pace that did not hold is tried again later each time.
class FramePace {
public:
    static constexpr uint8_t kPeriods[] = {33, 25, 20, 17};  // ms, from slow to fast: 30, 40, 50 and 59 a second
    static constexpr size_t kPaces = sizeof kPeriods;
    static constexpr uint32_t kWindowMs = 1000;

    // Another page, or the same one built again: what the last one could keep up says nothing.
    void begin(uint32_t nowMs);
    // The fastest pace that may be used (an index in kPeriods).
    void limit(size_t fastest) { fastest_ = fastest < kPaces ? fastest : kPaces - 1; }
    // After each update, with how long it took; true when the pace changes.
    bool updated(uint32_t nowMs, uint32_t tookUs);

    uint32_t periodMs() const { return kPeriods[pace_]; }

private:
    // An update fits in a period when it leaves this share of it to the rest: CAN, the web page and the logs.
    static constexpr uint32_t kUsablePercent = 80;
    static bool fits(uint32_t tookUs, size_t pace) { return tookUs <= kPeriods[pace] * 10u * kUsablePercent; }
    void startWindow(uint32_t nowMs);

    size_t pace_ = 0;
    size_t fastest_ = kPaces - 1;
    uint32_t windowMs_ = 0;
    uint32_t updates_ = 0;
    uint32_t late_ = 0;     // took longer than the period itself
    uint32_t tooLong_ = 0;  // for the next pace
    uint8_t good_ = 0;      // windows in a row that the next pace would have kept up
    uint8_t wait_ = 0;      // how many it takes: more after a pace that did not hold
    size_t failed_ = kPaces;  // that pace
};

}  // namespace dash
