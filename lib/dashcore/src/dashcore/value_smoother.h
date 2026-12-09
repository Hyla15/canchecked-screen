#pragma once

#include <cstdint>

#include "value_table.h"

namespace dash {

// Calms a value down for the screen (display.json "refresh"): at most one new value per
// interval, the average of the fresh readings since the previous one. A value that goes
// missing or stale, or comes back, shows at once. Interval 0 passes every reading through.
class ValueSmoother {
public:
    void setInterval(uint32_t ms);
    void reset();

    // Feeds the latest reading (call once per frame). Returns true when the value to show
    // changed its moment: `shown()` is then the value to draw.
    bool feed(const ValueReading& in, uint32_t nowMs);

    const ValueReading& shown() const { return shown_; }
    uint32_t interval() const { return intervalMs_; }

private:
    uint32_t intervalMs_ = 0;
    double sum_ = 0;
    uint32_t count_ = 0;
    uint32_t lastEmitMs_ = 0;
    bool emitted_ = false;
    ValueReading shown_;
};

}  // namespace dash
