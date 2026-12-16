#include "custom_layout.h"

#include <algorithm>
#include <cmath>

namespace dash {

namespace {

int16_t scaled(int v, float s) { return int16_t(std::lround(float(v) * s)); }

}  // namespace

std::vector<Rect> arrangeCustom(const CustomLayout& layout, const Viewport& vp, int16_t margin) {
    std::vector<Rect> out;
    out.reserve(layout.items.size());
    const float sx = layout.isSet() ? float(vp.width()) / float(layout.width) : 1.0f;
    const float sy = layout.isSet() ? float(vp.height()) / float(layout.height) : 1.0f;
    const int left = margin, top = margin;
    const int right = vp.width() - margin, bottom = vp.height() - margin;
    for (const CustomItem& item : layout.items) {
        const int x0 = std::max<int>(left, scaled(item.rect.x, sx));
        const int y0 = std::max<int>(top, scaled(item.rect.y, sy));
        const int x1 = std::min<int>(right, scaled(item.rect.x + item.rect.w, sx));
        const int y1 = std::min<int>(bottom, scaled(item.rect.y + item.rect.h, sy));
        Rect r;
        if (x1 > x0 && y1 > y0) r = alignEvenInward(Rect{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)});
        if (r.w < 8 || r.h < 8) r = Rect{};
        out.push_back(r);
    }
    return out;
}

}  // namespace dash
