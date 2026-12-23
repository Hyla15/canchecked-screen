#pragma once

#include <cstdint>

// Dims the screen while the dashboard itself gets too hot (device.json "display"."hot"): an AMOLED panel wears faster when it is
// both hot and bright. The temperature is that of the display and of nothing else, so it is no value for a page, an alert, a rule
// or a log: people would take it for their engine's.
namespace dash {

struct HotConfig {
    static constexpr int kMinC = 50, kMaxC = 100, kDefaultC = 80;

    bool enabled = false;
    int limitC = kDefaultC;

    bool operator==(const HotConfig& o) const { return enabled == o.enabled && limitC == o.limitC; }
    bool operator!=(const HotConfig& o) const { return !(*this == o); }
};

class HotDimmer {
public:
    // It dims at the limit, and gets brighter again this much under it. In between it stays as it is, so it does not go
    // to and fro.
    static constexpr float kMarginC = 5;
    static constexpr uint32_t kSettleMs = 5000;  // a temperature counts once it has been so for this long

    // Often (every update of the screen will do). `tempC`: NaN without a reading, and then nothing is dimmed.
    void update(const HotConfig& cfg, float tempC, uint32_t nowMs);

    // What the panel gets when `chosen` is the brightness somebody set, which stays as it is. Never brighter than that,
    // and never so dark that it cannot be read.
    uint8_t brightness(uint8_t chosen) const;
    // Whether that is darker than `chosen`.
    bool dims(uint8_t chosen) const { return brightness(chosen) < chosen; }

private:
    enum class Way : uint8_t { Stay, Darker, Brighter };

    float share_ = 1;  // of the brightness
    Way way_ = Way::Brighter;      // where it goes
    Way seen_ = Way::Brighter;     // what the temperature asks for, since seenMs_
    uint32_t seenMs_ = 0;
    uint32_t lastMs_ = 0;
    bool started_ = false;
};

// When to say on the screen that it is dimmed: at the start of it, and shortly every minute after that, as it stands
// over the lowest values.
class HotNotice {
public:
    static constexpr uint32_t kFirstMs = 10000, kEveryMs = 60000, kAgainMs = 4000;

    bool shows(bool dimmed, uint32_t nowMs);

private:
    bool dimmed_ = false, first_ = false;
    uint32_t sinceMs_ = 0;
};

}  // namespace dash
