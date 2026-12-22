#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace dash {

// Screen geometry helpers. Layouts work in proportions of the screen and ask the
// viewport where content fits, so the same layout works on round and rectangular panels
// of any resolution.

struct Rect {
    int16_t x = 0, y = 0, w = 0, h = 0;

    bool empty() const { return w <= 0 || h <= 0; }
    int16_t right() const { return int16_t(x + w); }
    int16_t bottom() const { return int16_t(y + h); }
};

// AMOLED controllers such as the CO5300 ignore windows whose x/y/w/h are odd. Align
// inwards so the result stays inside the original area.
inline Rect alignEvenInward(Rect r) {
    const int16_t x0 = int16_t((r.x + 1) & ~1);
    const int16_t y0 = int16_t((r.y + 1) & ~1);
    const int16_t x1 = int16_t(r.right() & ~1);
    const int16_t y1 = int16_t(r.bottom() & ~1);
    return Rect{x0, y0, int16_t(x1 - x0), int16_t(y1 - y0)};
}

// Outwards to even edges, counted from the corner of `within` (a sprite that is sent from its
// own corner), and cut to `within`. Empty when nothing of `r` lies in it.
inline Rect alignEvenOutward(const Rect& r, const Rect& within) {
    const int x0 = std::max<int>(within.x, within.x + ((r.x - within.x) & ~1));
    const int y0 = std::max<int>(within.y, within.y + ((r.y - within.y) & ~1));
    const int x1 = std::min<int>(within.right(), within.x + ((r.right() - within.x + 1) & ~1));
    const int y1 = std::min<int>(within.bottom(), within.y + ((r.bottom() - within.y + 1) & ~1));
    if (x1 <= x0 || y1 <= y0) return Rect{};
    return Rect{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)};
}

inline bool intersects(const Rect& a, const Rect& b) {
    return !a.empty() && !b.empty() && a.x < b.right() && b.x < a.right() && a.y < b.bottom() &&
           b.y < a.bottom();
}

// What lies in both (empty when they do not overlap).
inline Rect intersection(const Rect& a, const Rect& b) {
    const int x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
    const int x1 = std::min(a.right(), b.right()), y1 = std::min(a.bottom(), b.bottom());
    if (x1 <= x0 || y1 <= y0) return Rect{};
    return Rect{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)};
}

// Smallest rect that holds both (an empty one counts as nothing).
inline Rect unite(const Rect& a, const Rect& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    const int16_t x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    const int16_t x1 = std::max(a.right(), b.right()), y1 = std::max(a.bottom(), b.bottom());
    return Rect{x0, y0, int16_t(x1 - x0), int16_t(y1 - y0)};
}

// Every two rectangles that `together`(a, b) is true for become one, until none are left.
template <class Together>
void mergeRectsIf(std::vector<Rect>& rects, Together together) {
    for (bool merged = true; merged;) {
        merged = false;
        for (size_t i = 0; i < rects.size(); ++i) {
            for (size_t j = i + 1; j < rects.size();) {
                if (!together(rects[i], rects[j])) {
                    ++j;
                    continue;
                }
                rects[i] = unite(rects[i], rects[j]);
                rects[j] = rects.back();
                rects.pop_back();
                merged = true;
            }
        }
    }
}

// Whether one rectangle around both adds at most `extra` pixels: then it takes less time to
// draw and send them together than one by one.
inline bool betterTogether(const Rect& a, const Rect& b, size_t extra) {
    const auto count = [](const Rect& r) { return size_t(r.w) * r.h; };
    return count(unite(a, b)) <= count(a) + count(b) + extra;
}

class Viewport {
public:
    Viewport() = default;
    Viewport(int16_t width, int16_t height, bool round)
        : width_(width), height_(height), round_(round) {}

    int16_t width() const { return width_; }
    int16_t height() const { return height_; }
    bool round() const { return round_; }
    int16_t cx() const { return int16_t(width_ / 2); }
    int16_t cy() const { return int16_t(height_ / 2); }
    int16_t radius() const { return int16_t((width_ < height_ ? width_ : height_) / 2); }

    // Horizontal band from y to y+h (pixels), as wide as the visible area allows over its full
    // height, minus `margin` pixels on each side. Even-aligned for AMOLED controllers.
    Rect bandPx(int16_t y, int16_t h, int16_t margin = 8) const {
        int16_t halfW = int16_t(width_ / 2);
        if (round_) {
            // Narrowest row of the band is the one farthest from the centre.
            const float r = float(radius());
            const float dyTop = std::fabs(float(y - cy()));
            const float dyBot = std::fabs(float(y + h - cy()));
            const float dy = dyTop > dyBot ? dyTop : dyBot;
            halfW = dy >= r ? 0 : int16_t(std::sqrt(r * r - dy * dy));
        }
        halfW = int16_t(halfW - margin);
        if (halfW < 0) halfW = 0;
        return alignEvenInward(Rect{int16_t(cx() - halfW), y, int16_t(halfW * 2), h});
    }

    // `r` without the columns that are entirely in the corners a round screen does not have
    // (even-aligned outwards). Empty when nothing of it can be seen.
    Rect visiblePart(const Rect& r) const {
        const Rect whole{0, 0, width_, height_};
        if (!round_) return intersection(r, whole);
        // Its widest row is the one nearest to the centre. A pixel to spare on the edge.
        const int dy = r.y > cy() ? r.y - cy() : (r.bottom() < cy() ? cy() - r.bottom() : 0);
        if (dy > radius()) return Rect{};
        const int half = int(std::sqrt(float(radius()) * radius() - float(dy) * dy)) + 2;
        const Rect row{int16_t(cx() - half), r.y, int16_t(2 * half), r.h};
        return intersection(r, alignEvenOutward(row, whole));
    }

private:
    int16_t width_ = 0;
    int16_t height_ = 0;
    bool round_ = false;
};

// Splits `r` into `n` columns with `gap` pixels between them, even-aligned.
inline std::vector<Rect> splitColumns(Rect r, int n, int16_t gap) {
    std::vector<Rect> out;
    if (n <= 0) return out;
    const int16_t w = int16_t((r.w - gap * (n - 1)) / n);
    for (int i = 0; i < n; ++i) {
        out.push_back(alignEvenInward(Rect{int16_t(r.x + i * (w + gap)), r.y, w, r.h}));
    }
    return out;
}

// Same, in rows.
inline std::vector<Rect> splitRows(Rect r, int n, int16_t gap) {
    std::vector<Rect> out;
    if (n <= 0) return out;
    const int16_t h = int16_t((r.h - gap * (n - 1)) / n);
    for (int i = 0; i < n; ++i) {
        out.push_back(alignEvenInward(Rect{r.x, int16_t(r.y + i * (h + gap)), r.w, h}));
    }
    return out;
}

inline Rect offsetRect(Rect r, int16_t dx, int16_t dy) {
    return Rect{int16_t(r.x + dx), int16_t(r.y + dy), r.w, r.h};
}

// Screen rotation in quarter turns clockwise (0..3), as used by LovyanGFX's setRotation:
// with rotation 1 the logical origin sits at the panel's top-right corner, logical x runs
// down the panel and logical y runs right to left.
// Maps a rectangle in logical (rotated) coordinates to panel coordinates. panelW/panelH
// are the panel's own size. A sprite drawn with the same rotation and pushed unrotated to
// the returned rectangle shows upright on the rotated screen.
inline Rect rotateToPanel(Rect r, uint8_t rotation, int16_t panelW, int16_t panelH) {
    switch (rotation & 3) {
        case 1: return Rect{int16_t(panelW - (r.y + r.h)), r.x, r.h, r.w};
        case 2: return Rect{int16_t(panelW - (r.x + r.w)), int16_t(panelH - (r.y + r.h)), r.w, r.h};
        case 3: return Rect{r.y, int16_t(panelH - (r.x + r.w)), r.h, r.w};
        default: return r;
    }
}

// Logical point -> panel point for the same rotation.
inline void rotatePointToPanel(int16_t x, int16_t y, uint8_t rotation, int16_t panelW, int16_t panelH,
                               int16_t& px, int16_t& py) {
    switch (rotation & 3) {
        case 1: px = int16_t(panelW - 1 - y); py = x; break;
        case 2: px = int16_t(panelW - 1 - x); py = int16_t(panelH - 1 - y); break;
        case 3: px = y; py = int16_t(panelH - 1 - x); break;
        default: px = x; py = y; break;
    }
}

// The same for a place between the pixels (the middle of a circle): (0, 0) is the corner of
// the first pixel here, not the pixel itself.
inline void rotatePlaceToPanel(float x, float y, uint8_t rotation, int16_t panelW, int16_t panelH, float& px,
                               float& py) {
    switch (rotation & 3) {
        case 1: px = float(panelW) - y; py = x; break;
        case 2: px = float(panelW) - x; py = float(panelH) - y; break;
        case 3: px = y; py = float(panelH) - x; break;
        default: px = x; py = y; break;
    }
}

// And back: the logical point that panel point (px, py) shows.
inline void rotatePointFromPanel(int16_t px, int16_t py, uint8_t rotation, int16_t panelW, int16_t panelH,
                                 int16_t& x, int16_t& y) {
    switch (rotation & 3) {
        case 1: x = py; y = int16_t(panelW - 1 - px); break;
        case 2: x = int16_t(panelW - 1 - px); y = int16_t(panelH - 1 - py); break;
        case 3: x = int16_t(panelH - 1 - py); y = px; break;
        default: x = px; y = py; break;
    }
}

}  // namespace dash
