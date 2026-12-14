#pragma once

#include <cstdint>
#include <cstring>

// How a value is drawn in its place on the screen (display.json: a page's "styles" per
// slot, a custom item's "style"):
//  - Number: digits with label and unit, as before gauges existed;
//  - Gauge:  an analog dial with a needle and the label, no digits;
//  - Both:   the dial with the digits in it.
// Missing or unknown in display.json means Number, so older files keep their look.

namespace dash {

enum class WidgetStyle : uint8_t { Number, Gauge, Both };

inline const char* widgetStyleName(WidgetStyle s) {
    switch (s) {
        case WidgetStyle::Gauge: return "gauge";
        case WidgetStyle::Both: return "both";
        case WidgetStyle::Number: break;
    }
    return "number";
}

inline bool widgetStyleFromName(const char* name, WidgetStyle& out) {
    if (name == nullptr) return false;
    for (WidgetStyle s : {WidgetStyle::Number, WidgetStyle::Gauge, WidgetStyle::Both}) {
        if (std::strcmp(name, widgetStyleName(s)) == 0) {
            out = s;
            return true;
        }
    }
    return false;
}

inline bool hasDial(WidgetStyle s) { return s != WidgetStyle::Number; }

}  // namespace dash
