#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Values that do not come from the CAN bus: the G-forces of the dashboard's own sensor, and the
// difference of two values ("A minus B", display.json "differences"). They have a key, a label, a
// unit and a place in the value table like any other value, so numbers, gauges, alerts and peaks
// need not know (value_catalog.h addOwnValues(), own_value_feed.h). The web page has the same rules
// in web/js/model/own_values.js; test/fixtures/own_values.json has examples for both.

namespace dash {

// What the motion sensor measures, in g and as the car moves: to the right (in a right-hand bend)
// and forwards (while it accelerates) are positive.
enum class Motion : uint8_t { Lateral, Longitudinal, Total, Count };

constexpr size_t kMotionCount = size_t(Motion::Count);
constexpr uint8_t kMotionDecimals = 2;

struct MotionInfo {
    const char* id;     // its key in display.json
    const char* label;
    float most;         // what the sensor measures at most
    float scale;        // where its gauges end; one with two directions starts at minus that
    bool twoWays;       // false: never below 0
};

const MotionInfo& motionInfo(Motion m);
bool motionFromId(const char* id, Motion& out);

// A minus B: two values of the same kind from the CAN bus.
struct Difference {
    uint8_t id = 0;  // 1..kMaxDifferences; its key is differenceKey(id)
    std::string a, b;

    bool operator==(const Difference& o) const { return id == o.id && a == o.a && b == o.b; }
};

constexpr uint8_t kMaxDifferences = 8;

std::string differenceKey(uint8_t id);  // "diff1"
bool differenceFromKey(const std::string& key, uint8_t& id);

// So many places of the value table come after those of the CAN bus.
constexpr size_t kMaxOwnValues = kMotionCount + kMaxDifferences;

}  // namespace dash
