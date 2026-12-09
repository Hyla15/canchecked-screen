#include "nav.h"

#include <cctype>

namespace dash {
namespace {

const char* const kNames[kNavActionCount] = {"left", "right", "up", "down", "click"};

bool equalsIgnoreCase(const char* a, const char* b) {
    for (; *a && *b; ++a, ++b) {
        if (std::tolower(static_cast<unsigned char>(*a)) != *b) return false;
    }
    return *a == *b;
}

}  // namespace

const char* navActionName(NavAction a) {
    const uint8_t i = uint8_t(a);
    return i < kNavActionCount ? kNames[i] : "?";
}

bool navActionFromName(const char* name, NavAction& out) {
    if (name == nullptr) return false;
    for (uint8_t i = 0; i < kNavActionCount; ++i) {
        if (equalsIgnoreCase(name, kNames[i])) {
            out = NavAction(i);
            return true;
        }
    }
    return false;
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
