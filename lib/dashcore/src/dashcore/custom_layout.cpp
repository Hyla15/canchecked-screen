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

Rect unite(const Rect& a, const Rect& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    const int16_t x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    const int16_t x1 = std::max(a.right(), b.right()), y1 = std::max(a.bottom(), b.bottom());
    return Rect{x0, y0, int16_t(x1 - x0), int16_t(y1 - y0)};
}

std::vector<std::vector<size_t>> overlapGroups(const std::vector<Rect>& rects) {
    const size_t n = rects.size();
    std::vector<size_t> parent(n);
    for (size_t i = 0; i < n; ++i) parent[i] = i;
    auto root = [&](size_t i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    for (size_t i = 0; i < n; ++i) {
        for (size_t j = i + 1; j < n; ++j) {
            if (intersects(rects[i], rects[j])) {
                const size_t a = root(i), b = root(j);
                if (a != b) parent[std::max(a, b)] = std::min(a, b);
            }
        }
    }
    std::vector<std::vector<size_t>> groups;
    std::vector<int> groupOf(n, -1);
    for (size_t i = 0; i < n; ++i) {
        if (rects[i].empty()) continue;
        const size_t r = root(i);
        if (groupOf[r] < 0) {
            groupOf[r] = int(groups.size());
            groups.emplace_back();
        }
        groups[size_t(groupOf[r])].push_back(i);
    }
    return groups;
}

}  // namespace dash
