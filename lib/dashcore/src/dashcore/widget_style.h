#pragma once

#include <cstdint>

#include "text_util.h"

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
    return enumFromName(name, widgetStyleName, 0, size_t(WidgetStyle::Both) + 1, out);
}

inline bool hasDial(WidgetStyle s) { return s != WidgetStyle::Number; }

// Where the label of a number goes, in the row above it (a page's "labelAligns" per slot, a
// custom item's "labelAlign"). The number itself stays in the middle.
enum class LabelAlign : uint8_t { Center, Left, Right };

inline const char* labelAlignName(LabelAlign a) {
    switch (a) {
        case LabelAlign::Left: return "left";
        case LabelAlign::Right: return "right";
        case LabelAlign::Center: break;
    }
    return "center";
}

inline bool labelAlignFromName(const char* name, LabelAlign& out) {
    return enumFromName(name, labelAlignName, 0, size_t(LabelAlign::Right) + 1, out);
}

}  // namespace dash
