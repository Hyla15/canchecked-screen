#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gauge_look.h"
#include "viewport.h"
#include "widget_style.h"

// A page the user lays out by hand (layout id "custom"): values, the CAN status line, a clock
// and dividing lines placed anywhere, in any size. The web page edits it in two modes:
//  - easy: snapped to a grid, no overlap, inside the visible area;
//  - free: any position, overlap allowed (later items are drawn on top).
// The firmware draws what is stored in either mode; the mode only matters to the editor.
// display.json: page "custom" (see docs/profile-schema.md).

namespace dash {

constexpr const char* kCustomLayoutId = "custom";
constexpr size_t kMaxCustomItems = 12;   // without the lines
constexpr size_t kMaxCustomLines = 12;
constexpr int16_t kCustomMinSide = 16;   // smaller items in display.json are ignored
constexpr int16_t kCustomMaxCanvas = 2048;
constexpr int16_t kLineMinThickness = 2;  // the panel takes even places and sizes only
constexpr int16_t kLineMaxThickness = 20;
constexpr uint32_t kLineDefaultColor = 0x808080;

enum class CustomItemType : uint8_t { Value, Status, Clock, Line };

struct CustomItem {
    CustomItemType type = CustomItemType::Value;
    std::string key;         // Value: what it shows ("rpm", "768:RPM", ...)
    Rect rect;               // in the canvas of the CustomLayout
    bool big = false;        // big-number style: larger digits, never slowed down
    WidgetStyle style = WidgetStyle::Number;  // Value: digits, a gauge, or both
    LabelAlign labelAlign = LabelAlign::Center;  // Value: where its label is (Number style only)
    bool hasLook = false;    // Value: the gauge has a look of its own ("look"); else the default look
    GaugeLook look;
    bool bar = false;        // bar along the bottom, from barMin to barMax (Number style only)
    float barMin = 0.0f;
    float barMax = 7500.0f;
    bool seconds = false;    // Clock: "14:05:09" instead of "14:05"
    bool hour12 = false;     // Clock: "2:05 PM" instead of "14:05"
    uint32_t color = kLineDefaultColor;  // Line: 0xRRGGBB

    bool operator==(const CustomItem& o) const {
        return type == o.type && key == o.key && rect.x == o.rect.x && rect.y == o.rect.y &&
               rect.w == o.rect.w && rect.h == o.rect.h && big == o.big && style == o.style &&
               labelAlign == o.labelAlign && hasLook == o.hasLook && (!hasLook || look == o.look) &&
               bar == o.bar && barMin == o.barMin && barMax == o.barMax && seconds == o.seconds &&
               hour12 == o.hour12 && color == o.color;
    }
};

struct CustomLayout {
    bool freeMode = false;
    // The canvas the rects were made for (the screen when they were edited). The firmware
    // scales them when the screen differs (another rotation of a rectangular panel).
    int16_t width = 0;
    int16_t height = 0;
    std::vector<CustomItem> items;  // drawing order: later items on top

    bool isSet() const { return width > 0 && height > 0; }
};

// A line's rect: it runs along its longer side (a square one across the screen), and the other
// side is its thickness, made even and kept within kLineMinThickness..kLineMaxThickness.
inline bool lineIsVertical(const Rect& r) { return r.h > r.w; }
Rect lineRect(Rect r);

// Item rects on the screen `vp`: scaled from the canvas, kept `margin` pixels inside the
// screen (room for the pixel shift) and even-aligned. A line keeps its thickness. One rect per
// item, in item order; an empty rect for an item that has no room left.
std::vector<Rect> arrangeCustom(const CustomLayout& layout, const Viewport& vp, int16_t margin);

}  // namespace dash
