#include "nav.h"

#include "text_util.h"

namespace dash {
namespace {

const char* const kNames[kNavActionCount] = {"left", "right", "up", "down", "click", "mark", "record"};

}  // namespace

const char* navActionName(NavAction a) {
    const uint8_t i = uint8_t(a);
    return i < kNavActionCount ? kNames[i] : "?";
}

bool navActionFromName(const char* name, NavAction& out) {
    return enumFromName(name, navActionName, 0, kNavActionCount, out, NameCase::Ignore);
}

uint8_t pageAfter(NavAction action, uint8_t current, uint8_t count) {
    if (count == 0) return 0;
    if (current >= count) current = 0;
    switch (action) {
        case NavAction::Right: return uint8_t((current + 1) % count);
        case NavAction::Left: return uint8_t((current + count - 1) % count);
        default: return current;
    }
}

}  // namespace dash
