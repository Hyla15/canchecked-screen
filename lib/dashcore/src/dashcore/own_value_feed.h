#pragma once

#include <cstdint>
#include <vector>

#include "own_value.h"
#include "value_catalog.h"
#include "value_table.h"

namespace dash {

// What the motion sensor measured, for the task that writes the value table.
struct MotionReading {
    float g[kMotionCount] = {};
    uint32_t atMs = 0;
};

// Puts the values that do not come from the CAN bus in the value table. The table has one writer, so
// the CAN task does this: it takes the readings of the motion sensor (latest.h), and works out the
// differences from what is in the table.
class OwnValueFeed {
public:
    // Another catalog: the values have other places.
    void configure(const ValueCatalog& catalog);

    void put(ValueTable& table, const MotionReading& motion) const;

    // Works out every difference, a hundred times per second at most. One of which A or B does not
    // come in is taken out of the table: it has no number then.
    void update(ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs);

private:
    struct Pair {
        size_t slot;
        int a, b;  // slots; -1: there is none
    };

    static constexpr uint32_t kIntervalMs = 10;

    int motion_[kMotionCount] = {-1, -1, -1};
    std::vector<Pair> pairs_;
    uint32_t lastMs_ = 0;
};

}  // namespace dash
