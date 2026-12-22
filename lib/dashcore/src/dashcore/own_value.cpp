#include "own_value.h"

#include <cstring>

namespace dash {
namespace {

constexpr const char* kDifferencePrefix = "diff";

const MotionInfo kMotions[kMotionCount] = {
    {"g_lat", "G lat", 4, 1, true},
    {"g_long", "G long", 4, 1, true},
    {"g_total", "G total", 6, 1, false},
};

}  // namespace

const MotionInfo& motionInfo(Motion m) { return kMotions[m < Motion::Count ? size_t(m) : 0]; }

bool motionFromId(const char* id, Motion& out) {
    for (size_t i = 0; id != nullptr && i < kMotionCount; ++i) {
        if (std::strcmp(kMotions[i].id, id) != 0) continue;
        out = Motion(i);
        return true;
    }
    return false;
}

std::string differenceKey(uint8_t id) { return kDifferencePrefix + std::to_string(id); }

bool differenceFromKey(const std::string& key, uint8_t& id) {
    for (uint8_t i = 1; i <= kMaxDifferences; ++i) {
        if (key != differenceKey(i)) continue;
        id = i;
        return true;
    }
    return false;
}

}  // namespace dash
