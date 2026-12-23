#pragma once

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "correction_map.h"
#include "gauge_look.h"
#include "item_art.h"
#include "viewport.h"
#include "widget_style.h"

// A page the user lays out by hand (layout id "custom"): values, the CAN status line, a clock,
// dividing lines, a G-meter, graphs, correction maps, texts, icons and pictures placed anywhere, in any size. The web page edits it in two modes:
//  - easy: snapped to a grid, no overlap, inside the visible area;
//  - free: any position, overlap allowed (later items are drawn on top).
// The firmware draws what is stored in either mode; the mode only matters to the editor.
// display.json: page "custom" (see docs/profile-schema.md).

namespace dash {

constexpr const char* kCustomLayoutId = "custom";
constexpr size_t kMaxCustomItems = 12;   // values, status line and clock together; the others have their own
constexpr size_t kMaxCustomLines = 12;
constexpr size_t kMaxCustomGraphs = 4;
constexpr size_t kMaxCustomTexts = 8;
constexpr size_t kMaxCustomIcons = 8;
constexpr size_t kMaxCustomPictures = 4;
constexpr size_t kMaxCustomMaps = 2;
constexpr size_t kMaxMaps = 4;           // that are different, on all pages together (ScreenConfig::maps())
constexpr int16_t kCustomMinSide = 16;   // smaller items in display.json are ignored
constexpr int16_t kCustomMaxCanvas = 2048;
constexpr int16_t kLineMinThickness = 2;  // the panel takes even places and sizes only
constexpr int16_t kLineMaxThickness = 20;
constexpr uint32_t kLineDefaultColor = 0x808080;
constexpr uint32_t kArtDefaultColor = 0xFFFFFF;  // of a text and an icon; a picture has its own

// A number that may be left out (NAN: it is).
inline bool sameOrUnset(float a, float b) { return sameSetting(a, b); }

// One of the values of a gauge with more than one (designValues()): which it is, and what this gauge
// shows otherwise than the rest of the dashboard. The first is the item's own value, without a key here.
struct GaugePart {
    std::string key;                      // empty: nothing in this place
    std::string label;                    // empty: that of the value list
    uint32_t color = kNoColor;            // 0xRRGGBB; kNoColor: the design's
    float gaugeMin = NAN, gaugeMax = NAN;  // its scale, in its own unit; NAN: that of the value list

    bool operator==(const GaugePart& o) const {
        return key == o.key && label == o.label && color == o.color && sameOrUnset(gaugeMin, o.gaugeMin) && sameOrUnset(gaugeMax, o.gaugeMax);
    }
};

// What a G-meter shows (g_meter.h).
struct GMeterOptions {
    float range = 1;    // the G-force at the outer circle
    uint8_t trail = 3;  // how many seconds of its way the ball shows; 0: none
    bool flip = false;  // the ball goes to where the car is pushed instead: forwards is up
    bool peaks = true;  // the most in each direction

    static constexpr float kMinRange = 0.2f, kMaxRange = 4;
    static constexpr uint8_t kMaxTrail = 10;

    bool operator==(const GMeterOptions& o) const { return range == o.range && trail == o.trail && flip == o.flip && peaks == o.peaks; }
};

// What a graph shows (graph.h). Every number in the value's own unit; NAN: not set.
struct GraphOptions {
    uint8_t seconds = 30;
    bool wide = false;          // a rectangular plate instead of a round one
    float min = NAN, max = NAN; // the scale; not set: around what there is
    float helpAt = NAN;         // the line to compare with is at this number,
    std::string helpKey;        // or else at what another value is now ("": none)

    static constexpr uint8_t kMinSeconds = 10, kMaxSeconds = 60;
    static constexpr int16_t kMinWideW = 90, kMinWideH = 60;

    bool operator==(const GraphOptions& o) const {
        return seconds == o.seconds && wide == o.wide && sameOrUnset(min, o.min) && sameOrUnset(max, o.max) &&
               sameOrUnset(helpAt, o.helpAt) && helpKey == o.helpKey;
    }
};

// What a cell of a map shows (map_panel.h), from the same readings.
enum class MapShows : uint8_t {
    Factor,    // the correction: 1.05
    Percent,   // the same: +5
    Measured,  // the mixture that was measured, on average
};
const char* mapShowsName(MapShows s);
bool mapShowsFromName(const char* name, MapShows& out);

enum class MapNumbers : uint8_t { Auto, On, Off };  // Auto: where they can be read
const char* mapNumbersName(MapNumbers n);
bool mapNumbersFromName(const char* name, MapNumbers& out);

// How a correction map looks. None of it changes what is collected.
struct MapView {
    MapShows shows = MapShows::Factor;
    uint8_t cells = 6;           // so many across and up, even; a map with fewer shows all it has
    MapNumbers numbers = MapNumbers::Auto;  // in the cells
    bool bigNumber = true;       // that of the cell with the dot
    float span = 10;             // percent off that is all lean or all rich
    float goodAt = NAN;          // the mixture that is good where there is nothing to compare with; NAN: 14.7 (1 for lambda)
    bool wide = false;           // a rectangular plate instead of a round one

    static constexpr uint8_t kMinCells = 2, kMaxCells = 16;
    static constexpr float kMinSpan = 1, kMaxSpan = 50;
    static constexpr int16_t kMinWideW = 100, kMinWideH = 80;

    bool operator==(const MapView& o) const {
        return shows == o.shows && cells == o.cells && numbers == o.numbers && bigNumber == o.bigNumber && span == o.span &&
               sameSetting(goodAt, o.goodAt) && wide == o.wide;
    }
};

struct MapOptions {
    MapMeasures measures;
    MapRules rules;
    MapView view;

    bool operator==(const MapOptions& o) const { return measures == o.measures && rules == o.rules && view == o.view; }
};

enum class CustomItemType : uint8_t { Value, Status, Clock, Line, GMeter, Graph, Text, Icon, Picture, Map };
constexpr size_t kCustomItemTypes = 10;
const char* customItemTypeName(CustomItemType t);
bool customItemTypeFromName(const char* name, CustomItemType& out);
// How many of them a page can have. The kinds that share kMaxCustomItems give that.
size_t customItemLimit(CustomItemType t);
constexpr bool sharesItemLimit(CustomItemType t) {
    return t == CustomItemType::Value || t == CustomItemType::Status || t == CustomItemType::Clock;
}
// The design whose colours an item has that is no gauge of a value; Classic for one without.
constexpr GaugeDesign lookOfItem(CustomItemType t) {
    switch (t) {
        case CustomItemType::GMeter: return GaugeDesign::GMeter;
        case CustomItemType::Graph: return GaugeDesign::Graph;
        case CustomItemType::Map: return GaugeDesign::Map;
        default: return GaugeDesign::Classic;
    }
}
// A text, an icon or a picture (item_art.h).
constexpr bool isArt(CustomItemType t) { return t == CustomItemType::Text || t == CustomItemType::Icon || t == CustomItemType::Picture; }
// Whether `key` of an item is the value that it shows.
constexpr bool hasValue(CustomItemType t) { return t == CustomItemType::Value || t == CustomItemType::Graph; }

struct CustomItem {
    CustomItemType type = CustomItemType::Value;
    std::string key;         // Value, Graph: what it shows ("rpm", "768:RPM", ...)
    Rect rect;               // in the canvas of the CustomLayout
    bool big = false;        // big-number style: larger digits, never slowed down
    WidgetStyle style = WidgetStyle::Number;  // Value: digits, a gauge, or both
    LabelAlign labelAlign = LabelAlign::Center;  // Value: where its label is (Number style only); Text: where it is
    bool hasLook = false;    // Value: the gauge has a look of its own ("look"); else the default look
    GaugeLook look;          // GMeter, Graph, Map: its colours
    // Value, in its own unit; NAN: not chosen (placeOnScale() in plate_gauge.h).
    float zoneLow = NAN, zoneHigh = NAN;  // design Zones: where the middle zone begins and ends
    float middle = NAN;      // design Middle: where the arc starts
    std::vector<GaugePart> parts;  // a design with more values: by their places; what is not there is not chosen
    bool bar = false;        // bar along the bottom, from barMin to barMax (Number style only)
    float barMin = 0.0f;
    float barMax = 7500.0f;
    bool seconds = false;    // Clock: "14:05:09" instead of "14:05"
    bool hour12 = false;     // Clock: "2:05 PM" instead of "14:05"
    uint32_t color = kLineDefaultColor;  // Line, Text, Icon: 0xRRGGBB; Picture: all of it in this one, or kNoColor
    uint8_t opacity = 100;   // Text, Icon, Picture: percent
    std::string text;        // Text: UTF-8, at most kMaxTextBytes
    ItemIcon icon = ItemIcon::Warning;  // Icon
    uint8_t file = 0;        // Picture: 1..kBackgroundFiles
    GMeterOptions meter;     // GMeter
    GraphOptions graph;      // Graph
    std::shared_ptr<const MapOptions> map;  // Map: always there then

    bool operator==(const CustomItem& o) const {
        return type == o.type && key == o.key && rect.x == o.rect.x && rect.y == o.rect.y &&
               rect.w == o.rect.w && rect.h == o.rect.h && big == o.big && style == o.style &&
               labelAlign == o.labelAlign && hasLook == o.hasLook && (look == o.look || (!hasLook && lookOfItem(type) == GaugeDesign::Classic)) && meter == o.meter && graph == o.graph && sameMap(o) &&
               sameOrUnset(zoneLow, o.zoneLow) && sameOrUnset(zoneHigh, o.zoneHigh) && sameOrUnset(middle, o.middle) &&
               parts == o.parts &&
               bar == o.bar && barMin == o.barMin && barMax == o.barMax && seconds == o.seconds &&
               hour12 == o.hour12 && color == o.color && opacity == o.opacity && text == o.text && icon == o.icon && file == o.file;
    }
    bool sameMap(const CustomItem& o) const { return map == o.map || (map && o.map && *map == *o.map); }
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
