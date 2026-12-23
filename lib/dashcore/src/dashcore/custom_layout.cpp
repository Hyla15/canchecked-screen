#include "custom_layout.h"

#include <algorithm>
#include <cmath>

#include "text_util.h"

namespace dash {

namespace {

constexpr int kSmallest = 8;  // of what is left of an item on the screen

int16_t scaled(int v, float s) { return int16_t(std::lround(float(v) * s)); }

// Where a line `thickness` pixels thick starts to have its middle on `middle`: an even place, at
// most one pixel off, and the same middle again for every thickness (as web/js/model/custom_layout.js).
int lineStart(int middle, int thickness) { return (middle & ~1) - thickness / 4 * 2; }

// Where a line goes on the screen: `r` is its rect scaled to it, `thickness` what it has on every
// screen. Its ends are cut off at the margin. Empty when it lies beside the screen.
Rect arrangeLine(const Rect& r, bool vertical, int thickness, const Viewport& vp, int margin) {
    const int length = vertical ? vp.height() : vp.width(), width = vertical ? vp.width() : vp.height();
    const int from = (std::max<int>(margin, vertical ? r.y : r.x) + 1) & ~1;
    const int to = std::min<int>(length - margin, vertical ? r.bottom() : r.right()) & ~1;
    const int middle = (vertical ? r.x + r.right() : r.y + r.bottom()) / 2;
    if (to - from < kSmallest || middle < 0 || middle > width) return Rect{};
    const int start = std::max(margin, std::min((width - margin - thickness) & ~1, lineStart(middle, thickness)));
    return vertical ? Rect{int16_t(start), int16_t(from), int16_t(thickness), int16_t(to - from)}
                    : Rect{int16_t(from), int16_t(start), int16_t(to - from), int16_t(thickness)};
}

}  // namespace

const char* customItemTypeName(CustomItemType t) {
    switch (t) {
        case CustomItemType::Status: return "status";
        case CustomItemType::Clock: return "clock";
        case CustomItemType::Line: return "line";
        case CustomItemType::GMeter: return "gmeter";
        case CustomItemType::Graph: return "graph";
        case CustomItemType::Text: return "text";
        case CustomItemType::Icon: return "icon";
        case CustomItemType::Picture: return "picture";
        case CustomItemType::Map: return "map";
        case CustomItemType::Value: break;
    }
    return "value";
}

bool customItemTypeFromName(const char* name, CustomItemType& out) { return enumFromName(name, customItemTypeName, 0, kCustomItemTypes, out); }

const char* mapShowsName(MapShows s) {
    switch (s) {
        case MapShows::Percent: return "percent";
        case MapShows::Measured: return "measured";
        case MapShows::Factor: break;
    }
    return "factor";
}

bool mapShowsFromName(const char* name, MapShows& out) { return enumFromName(name, mapShowsName, 0, 3, out); }

const char* mapNumbersName(MapNumbers n) {
    switch (n) {
        case MapNumbers::On: return "on";
        case MapNumbers::Off: return "off";
        case MapNumbers::Auto: break;
    }
    return "auto";
}

bool mapNumbersFromName(const char* name, MapNumbers& out) { return enumFromName(name, mapNumbersName, 0, 3, out); }

size_t customItemLimit(CustomItemType t) {
    switch (t) {
        case CustomItemType::Line: return kMaxCustomLines;
        case CustomItemType::GMeter: return 1;
        case CustomItemType::Graph: return kMaxCustomGraphs;
        case CustomItemType::Text: return kMaxCustomTexts;
        case CustomItemType::Icon: return kMaxCustomIcons;
        case CustomItemType::Picture: return kMaxCustomPictures;
        case CustomItemType::Map: return kMaxCustomMaps;
        default: return kMaxCustomItems;
    }
}

Rect lineRect(Rect r) {
    const bool vertical = lineIsVertical(r);
    int16_t& thickness = vertical ? r.w : r.h;
    thickness = std::max<int16_t>(kLineMinThickness, std::min<int16_t>(kLineMaxThickness, int16_t((thickness + 1) & ~1)));
    return r;
}

std::vector<Rect> arrangeCustom(const CustomLayout& layout, const Viewport& vp, int16_t margin) {
    std::vector<Rect> out;
    out.reserve(layout.items.size());
    const float sx = layout.isSet() ? float(vp.width()) / float(layout.width) : 1.0f;
    const float sy = layout.isSet() ? float(vp.height()) / float(layout.height) : 1.0f;
    const int left = margin, top = margin;
    const int right = vp.width() - margin, bottom = vp.height() - margin;
    for (const CustomItem& item : layout.items) {
        const Rect from = item.type == CustomItemType::Line ? lineRect(item.rect) : item.rect;
        const int16_t fromX = scaled(from.x, sx), fromY = scaled(from.y, sy);
        const int16_t toX = scaled(from.x + from.w, sx), toY = scaled(from.y + from.h, sy);
        if (item.type == CustomItemType::Line) {
            const bool vertical = lineIsVertical(from);
            out.push_back(arrangeLine(Rect{fromX, fromY, int16_t(toX - fromX), int16_t(toY - fromY)}, vertical,
                                      vertical ? from.w : from.h, vp, margin));
            continue;
        }
        const int x0 = std::max<int>(left, fromX);
        const int y0 = std::max<int>(top, fromY);
        const int x1 = std::min<int>(right, toX);
        const int y1 = std::min<int>(bottom, toY);
        Rect r;
        if (x1 > x0 && y1 > y0) r = alignEvenInward(Rect{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)});
        if (r.w < kSmallest || r.h < kSmallest) r = Rect{};
        out.push_back(r);
    }
    return out;
}

}  // namespace dash
