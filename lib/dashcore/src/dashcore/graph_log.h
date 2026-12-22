#pragma once

#include <cstddef>
#include <cstdint>

#include "gauge.h"
#include "value_table.h"

// What a graph remembers (graph.h): of each column the lowest and the highest the value was in that time,
// so that something short still shows. It goes on whatever page is up.

namespace dash {

struct GraphColumn {
    float low = 1, high = 0;  // low over high: there was nothing

    bool empty() const { return !(low <= high); }
    void take(float v) {
        if (empty()) {
            low = high = v;
        } else if (v < low) {
            low = v;
        } else if (v > high) {
            high = v;
        }
    }
};

class GraphLog {
public:
    // Starts empty: `columns` of them for `spanMs` together, in `memory`, which must stay.
    void begin(GraphColumn* memory, size_t columns, uint32_t spanMs);
    // What the value is now; anything but a fresh one leaves a gap. True when a column is full, and
    // everything moves up.
    bool add(const ValueReading& now, uint32_t nowMs);
    void clear();

    size_t columns() const { return columns_; }
    // From the oldest to the newest that is full.
    const GraphColumn& column(size_t i) const { return memory_[(first_ + i) % columns_]; }
    // The lowest and the highest of all; false when there is nothing.
    bool range(float& low, float& high) const;
    // How often it moved up: another number means another picture.
    uint32_t moves() const { return moves_; }

private:
    void push(const GraphColumn& c);

    GraphColumn* memory_ = nullptr;
    size_t columns_ = 0, first_ = 0;
    uint32_t columnUs_ = 0, intoUs_ = 0, lastMs_ = 0, moves_ = 0;
    bool started_ = false;
    GraphColumn now_;
};

// The scale of a graph without one of its own: around what there is, between round numbers, and at least
// `least` high (all in the unit that is shown).
GaugeScale graphScale(float low, float high, float least);
// The same, that stays as it is while everything fits and fills enough of it.
GaugeScale keepGraphScale(const GaugeScale& now, float low, float high, float least);

}  // namespace dash
