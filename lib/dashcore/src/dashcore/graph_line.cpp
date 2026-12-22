#include "graph_line.h"

#include <algorithm>
#include <cmath>

#include "fast_math.h"
#include "pixels.h"
#include "viewport.h"

#include "fast_code.h"

namespace dash {
namespace {

constexpr GraphLine::Edge kNone{1, 0, 0, 0};
constexpr int kPace = 65536 / GraphLine::kSteps;  // over one pixel

int16_t toSteps(float v) { return int16_t(std::lround(v * float(GraphLine::kSteps))); }

// An edge that goes down by `slope` pixels per column covers that much of the column in part.
uint16_t paceOf(int twiceSlope) {
    const int over = std::max(GraphLine::kSteps, std::abs(twiceSlope) / 2);
    return uint16_t(65536 / over);
}

}  // namespace

void GraphLine::configure(const Rect& plot, int columnPx, float half, Edge* memory) {
    plot_ = plot;
    columnPx_ = std::max(1, columnPx);
    half_ = std::max(0.5f, std::min(float(kMostHalf), half));
    edges_ = memory;
    reach_ = int(std::ceil(half_)) - 1;
    for (int i = -reach_; i <= reach_; ++i) pen_[i + reach_] = std::sqrt(half_ * half_ - float(i * i));
    if (edges_ != nullptr) std::fill(edges_, edges_ + edges(plot_), kNone);
}

void GraphLine::setColor(uint16_t color) {
    colorChanged_ = colorChanged_ || color != color_;
    color_ = color;
}

void GraphLine::set(const GraphLog& log, float perUnit, float from) {
    if (edges_ == nullptr) return;
    const int n = int(log.columns()), w = plot_.w;
    if (n == 0) return;
    // The middle of the line in each column of pixels: the highest and the lowest of it.
    struct Middle {
        float top, bottom;
        bool there;
    };
    const float height = float(plot_.h);
    const auto place = [&](float v) { return float(plot_.y) + (1 - std::max(0.0f, std::min(1.0f, v * perUnit + from))) * height; };
    const float perColumn = 1.0f / float(columnPx_);
    int known = -2;
    Middle near[4] = {};  // the columns around: from the one before that at the left of a pixel
    const auto load = [&](int i) {
        if (i < 0 || i >= n) return Middle{0, 0, false};
        const GraphColumn& c = log.column(size_t(i));
        return c.empty() ? Middle{0, 0, false} : Middle{place(c.high), place(c.low), true};
    };
    const auto middle = [&](int x) {
        if (x < 0 || x >= w) return Middle{0, 0, false};
        const float at = std::max(0.0f, std::min(float(n - 1), (float(x) + 0.5f) * perColumn - 0.5f));
        const int i = int(at);
        if (i != known) {
            for (int k = 0; k < 4; ++k) near[k] = i == known + 1 && k < 3 ? near[k + 1] : load(i - 1 + k);
            known = i;
        }
        const float t = at - float(i);
        const Middle &a = near[1], &b = near[2];
        if (!a.there || !b.there) return t < 0.5f ? a : b;
        Middle m{a.top + (b.top - a.top) * t, a.bottom + (b.bottom - a.bottom) * t, true};
        // A peak lies between two pixels when a column has an even number of them: both have all of it.
        const auto peak = [&](const Middle& p, const Middle& before, const Middle& after) {
            if (p.top < after.top && (!before.there || p.top <= before.top)) m.top = p.top;
            if (p.bottom > after.bottom && (!before.there || p.bottom >= before.bottom)) m.bottom = p.bottom;
        };
        if (t * float(columnPx_) < 0.51f) peak(a, near[0], b);
        if ((1 - t) * float(columnPx_) < 0.51f) peak(b, near[3], a);
        return m;
    };
    Middle around[2 * kMostHalf + 1];
    const int all = 2 * reach_ + 1;
    for (int i = 0; i < all; ++i) around[i] = middle(i - reach_);
    for (int x = 0, oldest = 0; x < w; ++x) {
        Edge& e = edges_[x];
        const int here = oldest + reach_ < all ? oldest + reach_ : oldest + reach_ - all;
        if (!around[here].there) {
            e = kNone;
        } else {
            float top = 1e6f, bottom = -1e6f;
            for (int i = 0, k = oldest; i < all; ++i, k = k + 1 < all ? k + 1 : 0) {
                if (!around[k].there) continue;
                top = std::min(top, around[k].top - pen_[i]);
                bottom = std::max(bottom, around[k].bottom + pen_[i]);
            }
            e.top = toSteps(top);
            e.bottom = toSteps(bottom);
        }
        around[oldest] = middle(x + 1 + reach_);
        oldest = oldest + 1 < all ? oldest + 1 : 0;
    }
    for (int x = 0; x < w; ++x) {
        Edge& e = edges_[x];
        if (e.none()) continue;
        const Edge& before = x > 0 && !edges_[x - 1].none() ? edges_[x - 1] : e;
        const Edge& after = x + 1 < w && !edges_[x + 1].none() ? edges_[x + 1] : e;
        const int by = &before != &e && &after != &e ? 1 : 2;  // one side only: twice that
        e.topPace = paceOf((after.top - before.top) * by);
        e.bottomPace = paceOf((after.bottom - before.bottom) * by);
    }
}

void GraphLine::begin(const PlateCanvas& c) {
    int16_t x0, y0, x1, y1;
    rotatePointToPanel(c.area.x, c.area.y, c.rotation, c.panelW, c.panelH, x0, y0);
    rotatePointToPanel(int16_t(c.area.x + 1), c.area.y, c.rotation, c.panelW, c.panelH, x1, y1);
    turned_ = x1 == x0;
    // The first pixel of the widget on the panel, and which way it goes from there.
    int16_t x2, y2;
    rotatePointToPanel(c.area.x, int16_t(c.area.y + 1), c.rotation, c.panelW, c.panelH, x2, y2);
    fromX_ = x0;
    fromY_ = y0;
    stepX_ = turned_ ? x2 - x0 : x1 - x0;
    stepY_ = turned_ ? y1 - y0 : y2 - y0;
}

void GraphLine::takeChanges(AreaGrid& grid) {
    if (edges_ == nullptr) return;
    constexpr int kTogether = 8;  // columns of pixels
    Edge* const drawn = edges_ + plot_.w;
    const int w = plot_.w;
    for (int from = 0; from < w; from += kTogether) {
        const int to = std::min(w, from + kTogether);
        int top = INT16_MAX, bottom = INT16_MIN;
        for (int x = from; x < to; ++x) {
            if (edges_[x] == drawn[x] && !colorChanged_) continue;
            // An edge that is steep reaches half its height past its place.
            for (const Edge& e : {edges_[x], drawn[x]}) {
                if (e.none()) continue;
                top = std::min(top, e.top - 32768 / std::max<int>(1, e.topPace));
                bottom = std::max(bottom, e.bottom + 32768 / std::max<int>(1, e.bottomPace));
            }
            drawn[x] = edges_[x];
        }
        if (top > bottom) continue;
        grid.add(float(plot_.x + from), float(top) / kSteps, float(plot_.x + to), float(bottom) / kSteps);
    }
    colorChanged_ = false;
}

DASH_ALWAYS_INLINE void GraphLine::put(uint16_t& px, const Edge& e, int y) const {
    const int at = y * kSteps + kSteps / 2;
    const auto in = [](int by, int pace) { return std::max(0, std::min(256, 128 + (by * pace >> 8))); };
    const int cover = in(at - e.top, e.topPace) + in(e.bottom - at, e.bottomPace) - 256;
    if (cover <= 0) return;
    const uint32_t share = (uint32_t(cover) * kWholeShare + 128) >> 8;
    if (share == 0) return;
    px = share >= kWholeShare ? panelColor(color_) : panelColor(blendColor(panelColor(px), color_, share));
}

void GraphLine::paintRow(int y, int x0, int x1, uint16_t* row) const {
    if (edges_ == nullptr) return;
    if (!turned_) {
        const int wy = (y - fromY_) * stepY_;
        for (int x = x0; x < x1; ++x) {
            const int at = (x - fromX_) * stepX_ - plot_.x;
            if (at < 0 || at >= plot_.w || edges_[at].none()) continue;
            put(row[x], edges_[at], wy);
        }
        return;
    }
    const int at = (y - fromY_) * stepY_ - plot_.x;
    if (at < 0 || at >= plot_.w || edges_[at].none()) return;
    // From the first to the last pixel that it has something of.
    const Edge e = edges_[at];
    const int top = (e.top - 32768 / e.topPace) / kSteps - 1, bottom = (e.bottom + 32768 / e.bottomPace) / kSteps + 1;
    const int a = fromX_ + top * stepX_, b = fromX_ + bottom * stepX_;
    const int from = std::max(x0, std::min(a, b)), to = std::min(x1, std::max(a, b) + 1);
    for (int x = from; x < to; ++x) put(row[x], e, (x - fromX_) * stepX_);
}

}  // namespace dash
