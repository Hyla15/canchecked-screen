#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "screen_config.h"
#include "value_catalog.h"
#include "value_table.h"

namespace dash {

// The highest or the lowest a value has been since the dashboard started (display.json "peak"),
// on whatever page it is. It sees the same readings as the alerts: what is in the value table at
// each update of the screen. In the value's own unit, like the table.
//
// The lowest value counts only while the engine runs, and not in its first seconds: without
// that the lowest oil pressure is always 0, and the lowest voltage that of the starter motor.
// In a profile without an RPM it always counts.
class PeakKeeper {
public:
    // Takes the values that have one; those that had one already keep it. Not when `source`
    // changed: the numbers come from another profile then.
    void configure(const std::vector<ScreenValue>& values, const ValueCatalog& catalog, uint32_t source);
    void update(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs);
    // Of screen value `index`; Missing while there is none.
    ValueReading peak(size_t index) const;
    // Starts again (knob click, web page). Returns how many there were.
    size_t clear();

private:
    struct Kept {
        std::string key;
        PeakKind kind = PeakKind::None;
        int slot = -1;  // of the value table; -1: not in the profile
        bool known = false;
        float value = 0;
    };
    bool engineRuns(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs);

    std::vector<Kept> values_;  // as display.json "values"
    uint32_t source_ = 0;
    int rpmSlot_ = -1;
    bool turns_ = false;  // the engine, since turnsSinceMs_
    uint32_t turnsSinceMs_ = 0;
    bool settled_ = false;  // and for kPeakAfterMs by now
};

// When the lowest value counts: from this RPM on, after this long.
constexpr float kPeakRpm = 500;
constexpr uint32_t kPeakAfterMs = 5000;

}  // namespace dash
