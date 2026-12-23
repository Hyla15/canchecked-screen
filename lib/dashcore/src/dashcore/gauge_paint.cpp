#include "gauge_paint.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include "fast_math.h"
#include "layout.h"

#include "fast_code.h"

namespace dash {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kFar = 1e6f;
constexpr float kNoHole = -1000;  // the inner radius of a disc: far from every pixel, and it fits in toFixed()

// How much of a pixel something covers, in fixed point: 1 is kOne. A pixel gets exactly the same then
// whatever part it is painted in.
constexpr int kOne = 1 << 16;

DASH_ALWAYS_INLINE int toFixed(float v) { return int(v * float(kOne)); }

// How much lies between two edges, `before` and `after` the middle of the pixel.
DASH_ALWAYS_INLINE int between(int before, int after) { return std::max(0, std::min(kOne / 2, before) + std::min(kOne / 2, after)); }

// Gives a pixel the share of `color` that the shape covers of it.
DASH_ALWAYS_INLINE void put(uint16_t& px, uint16_t color, int cover, bool hard) {
    if (hard) {
        if (cover >= kOne / 2) px = panelColor(color);
        return;
    }
    const uint32_t share = (uint32_t(cover) * kWholeShare + kOne / 2) / kOne;
    if (share >= kWholeShare) px = panelColor(color);
    else if (share > 0) px = panelColor(blendColor(panelColor(px), color, share));
}

// Something that grows by the same for every pixel of a row.
struct Along {
    int at, step;
    Along(float from, float perPixel) : at(toFixed(from)), step(toFixed(perPixel)) {}
    DASH_ALWAYS_INLINE int operator()(int n) const { return at + n * step; }
};

// A stretch of a row.
struct Span {
    float from, to;
    Span with(const Span& o) const { return {std::max(from, o.from), std::min(to, o.to)}; }
};

// 1 / a, for where(); 0 for an edge along the rows.
float slopeOf(float a) { return std::fabs(a) < 1e-5f ? 0 : 1 / a; }

// Where a * dx + b >= at, for dx along a row, with slopeOf(a).
DASH_ALWAYS_INLINE Span where(float slope, float b, float at) {
    if (slope == 0) return b >= at ? Span{-kFar, kFar} : Span{kFar, -kFar};
    const float dx = (at - b) * slope;
    return slope > 0 ? Span{dx, kFar} : Span{-kFar, dx};
}

void placeOnPanel(const PlateCanvas& c, float x, float y, float& px, float& py) {
    rotatePlaceToPanel(float(c.area.x) + x, float(c.area.y) + y, c.rotation, c.panelW, c.panelH, px, py);
}

// A direction of the screen (degrees) on the panel.
void directionOnPanel(const PlateCanvas& c, float angle, float& x, float& y) {
    const float a = (angle + 90.0f * float(c.rotation & 3)) * kPi / 180;
    x = std::cos(a);
    y = std::sin(a);
}

}  // namespace

// ---- shapes ------------------------------------------------------------------------------

void ShapePainter::prepare(const PlateCanvas& canvas, const PlateInks& inks, const std::vector<GaugeShape>& shapes) {
    canvas_ = canvas.pixels.area;
    pieces_.clear();
    for (const GaugeShape& s : shapes) {
        uint16_t color = toRgb565(s.color);
        bool hard = false;
        if (s.veil == GaugeShape::Veil::Face) {
            color = inks.face;
            hard = inks.faceVeil;
        } else if (s.veil == GaugeShape::Veil::Track && inks.trackVeil) {
            color = inks.track;
            hard = true;
        }
        switch (s.kind) {
            case GaugeShape::Kind::Arc: addArc(canvas, s, color, hard); break;
            case GaugeShape::Kind::Disc: addDisc(canvas, s, color, hard); break;
            case GaugeShape::Kind::Line: addWedge(canvas, s, color, hard); break;
            default: break;  // a text (TextPainter)
        }
    }
}

void ShapePainter::add(Piece p, float left, float top, float right, float bottom) {
    const Rect& in = canvas_;
    const int x0 = clampDown(left - 1, in.x, in.right()), y0 = clampDown(top - 1, in.y, in.bottom());
    const int x1 = clampUp(right + 1, in.x, in.right()), y1 = clampUp(bottom + 1, in.y, in.bottom());
    p.box = Rect{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)};
    if (p.box.empty()) return;
    for (int i = 0; i < 2; ++i) p.cutSlope[i] = slopeOf(p.cutX[i]);
    const auto squared = [](float r) { return r > 0 ? r * r : -1.0f; };
    p.none2 = squared(p.outer + 0.5f);
    p.all2 = squared(p.outer - 0.5f);
    p.from2 = squared(std::max(p.inner, p.innerEnd) + 0.5f);
    p.hole2 = squared(std::min(p.inner, p.innerEnd) - 0.5f);
    p.column = int(std::floor(p.x));
    p.offset = float(p.column) + 0.5f - p.x;
    // How far a pixel is from a circle: (d * d - r * r) / 2r, to 0.02 of a pixel at the edge, where it
    // counts, and that takes no root.
    constexpr float kRound = 12;
    p.round = !p.wedge && p.outer >= kRound && p.inner == p.innerEnd && (p.inner >= kRound || p.inner < 0);
    if (p.round) {
        p.toOuter = Edge(p.outer);
        p.toInner = Edge(p.inner < 0 ? kRound : p.inner);
    }
    pieces_.push_back(p);
}

// In pieces of at most half a turn: each is what lies on one side of both its ends.
void ShapePainter::addArc(const PlateCanvas& c, const GaugeShape& s, uint16_t color, bool hard) {
    const float sweep = s.a1 - s.a0;
    if (sweep <= 0 || s.r0 <= 0) return;
    Piece p;
    p.color = color;
    p.hard = hard;
    placeOnPanel(c, s.x, s.y, p.x, p.y);
    p.outer = s.r0;
    p.inner = s.r1;
    p.innerEnd = s.r2;
    directionOnPanel(c, s.a0, p.startX, p.startY);
    p.sweep = sweep * kPi / 180;
    p.grow = (s.r2 - s.r1) / p.sweep;
    if (sweep >= 359.99f) {
        add(p, p.x - s.r0, p.y - s.r0, p.x + s.r0, p.y + s.r0);
        return;
    }
    const int n = sweep > 90 ? int(std::ceil(sweep / 90)) : 1;  // short ones have a small box
    p.cuts = 2;
    for (int i = 0; i < n; ++i) {
        const float a0 = s.a0 + sweep * float(i) / float(n), a1 = i + 1 == n ? s.a1 : s.a0 + sweep * float(i + 1) / float(n);
        float x0, y0, x1, y1;
        directionOnPanel(c, a0, x0, y0);
        directionOnPanel(c, a1, x1, y1);
        // Clockwise of the first, and not of the second.
        p.cutX[0] = -y0;
        p.cutY[0] = x0;
        p.cutX[1] = y1;
        p.cutY[1] = -x1;
        p.seam[0] = i > 0;
        p.seam[1] = i + 1 < n;
        const float in = std::min(s.r1, s.r2);
        float left = kFar, top = kFar, right = -kFar, bottom = -kFar;
        const auto reach = [&](float x, float y, float r) {
            left = std::min(left, p.x + x * r);
            right = std::max(right, p.x + x * r);
            top = std::min(top, p.y + y * r);
            bottom = std::max(bottom, p.y + y * r);
        };
        for (const float r : {in, s.r0}) {
            reach(x0, y0, r);
            reach(x1, y1, r);
        }
        for (const auto& d : {std::pair<float, float>{1, 0}, {0, 1}, {-1, 0}, {0, -1}}) {
            if (p.cutX[0] * d.first + p.cutY[0] * d.second >= 0 && p.cutX[1] * d.first + p.cutY[1] * d.second >= 0) {
                reach(d.first, d.second, s.r0);
            }
        }
        add(p, left, top, right, bottom);
    }
}

void ShapePainter::addDisc(const PlateCanvas& c, const GaugeShape& s, uint16_t color, bool hard) {
    if (s.r <= 0) return;
    Piece p;
    p.color = color;
    p.hard = hard;
    placeOnPanel(c, s.x, s.y, p.x, p.y);
    p.outer = s.r;
    p.inner = p.innerEnd = kNoHole;
    float left = p.x - s.r, top = p.y - s.r, right = p.x + s.r, bottom = p.y + s.r;
    if (s.cut) {
        if (s.y1 <= s.y0) return;
        p.cuts = 2;
        float downX, downY;
        directionOnPanel(c, 90, downX, downY);
        downX = std::round(downX);  // along the pixels
        downY = std::round(downY);
        p.cutX[0] = downX;
        p.cutY[0] = downY;
        p.cutAt[0] = s.y0 - s.y;
        p.cutX[1] = -downX;
        p.cutY[1] = -downY;
        p.cutAt[1] = s.y - s.y1;
        const auto limit = [&](float dir, float middle, float& lo, float& hi) {
            if (dir > 0) {
                lo = std::max(lo, middle + s.y0 - s.y);
                hi = std::min(hi, middle + s.y1 - s.y);
            } else if (dir < 0) {
                lo = std::max(lo, middle - (s.y1 - s.y));
                hi = std::min(hi, middle - (s.y0 - s.y));
            }
        };
        limit(downX, p.x, left, right);
        limit(downY, p.y, top, bottom);
        if (right <= left || bottom <= top) return;
    }
    add(p, left, top, right, bottom);
}

void ShapePainter::addWedge(const PlateCanvas& c, const GaugeShape& s, uint16_t color, bool hard) {
    Piece p;
    p.wedge = true;
    p.color = color;
    p.hard = hard;
    float x1, y1;
    placeOnPanel(c, s.x, s.y, p.x, p.y);
    placeOnPanel(c, s.x1, s.y1, x1, y1);
    p.length = std::hypot(x1 - p.x, y1 - p.y);
    if (p.length <= 0) return;
    p.dirX = (x1 - p.x) / p.length;
    p.dirY = (y1 - p.y) / p.length;
    p.slopeX = slopeOf(p.dirX);
    p.slopeY = slopeOf(p.dirY);
    p.half0 = s.t0;
    p.half1 = s.t1;
    p.grow = (s.t1 - s.t0) / p.length;
    const float w0 = std::fabs(p.dirY) * s.t0, h0 = std::fabs(p.dirX) * s.t0;
    const float w1 = std::fabs(p.dirY) * s.t1, h1 = std::fabs(p.dirX) * s.t1;
    add(p, std::min(p.x - w0, x1 - w1), std::min(p.y - h0, y1 - h1), std::max(p.x + w0, x1 + w1), std::max(p.y + h0, y1 + h1));
}

// From (d * d - r * r) in 1/256 to how far that is from the edge.
ShapePainter::Edge::Edge(float r) : most(int(r * 512)), per(int(float(1 << 19) / r)) {}

DASH_ALWAYS_INLINE int ShapePainter::Edge::operator()(int squares) const { return std::max(-most, std::min(most, squares)) * per / (1 << 12); }

// The inner radius in the direction of (dx, dy).
DASH_IN_RAM float ShapePainter::innerAt(const Piece& p, float dx, float dy) {
    float a = fastAngle(p.startX * dy - p.startY * dx, p.startX * dx + p.startY * dy);
    if (a < (p.sweep - 2 * kPi) / 2) a += 2 * kPi;  // more than half the gap before the start
    return p.inner + p.grow * std::max(0.0f, std::min(p.sweep, a));
}

// A row of a ring: on both sides of the hole what is only partly in it, and in between at once what
// is all in it.
DASH_IN_RAM void ShapePainter::paintRing(const Piece& p, int y, int x0, int x1, uint16_t* row) {
    const float dy = float(y) + 0.5f - p.y;
    const float dy2 = dy * dy;
    const float shift = 0.5f - p.x;  // the middle of pixel x is at x + shift
    // Mostly a row has no edge in it: it has nothing of the ring, or is all in it.
    const float first = float(x0) + shift, last = float(x1 - 1) + shift;
    const float first2 = first * first + dy2, last2 = last * last + dy2;
    const float near2 = first > 0 ? first2 : (last < 0 ? last2 : dy2), far2 = std::max(first2, last2);
    if (near2 >= p.none2 || far2 <= p.hole2) return;
    float cutAt[2] = {};
    bool uncut = true;
    for (int i = 0; i < p.cuts; ++i) {
        cutAt[i] = p.cutY[i] * dy - p.cutAt[i];
        const float a = p.cutX[i] * first + cutAt[i], b = p.cutX[i] * last + cutAt[i];
        if (std::max(a, b) < (p.seam[i] ? -0.01f : -0.5f)) return;
        uncut = uncut && std::min(a, b) >= (p.seam[i] ? 0.01f : 0.5f);
    }
    if (uncut && far2 <= p.all2 && near2 >= p.from2) return fillRow(row + x0, x1 - x0, panelColor(p.color));

    const float reach = fastRoot(p.none2 - dy2);
    const float solid = p.all2 > dy2 ? fastRoot(p.all2 - dy2) : -1;
    const float hole = fastRoot(p.hole2 - dy2);
    const float edge = fastRoot(p.from2 - dy2);
    Span some{-kFar, kFar}, all{-kFar, kFar};
    for (int i = 0; i < p.cuts; ++i) {
        some = some.with(where(p.cutSlope[i], cutAt[i], p.seam[i] ? -0.01f : -0.5f));
        all = all.with(where(p.cutSlope[i], cutAt[i], p.seam[i] ? 0.01f : 0.5f));
    }
    // How much of a pixel lies between both edges, and with the cuts. Pixels are counted from the
    // middle, so that one gets the same whatever part it is painted in.
    const int twice = int(p.offset * 512);
    const float middle2 = p.offset * p.offset + dy2;
    const int toOuter = p.round ? int((p.outer * p.outer - middle2) * 256) : 0;
    const int toInner = !p.round ? 0 : (p.inner < 0 ? 1 << 28 : int((middle2 - p.inner * p.inner) * 256));
    const auto band = [&](int x) __attribute__((always_inline)) {
        const int n = x - p.column;
        if (p.round) {
            const int squares = (n * 256 + twice) * n;
            return between(p.toInner(toInner + squares), p.toOuter(toOuter - squares));
        }
        const float dx = float(n) + p.offset, d = fastRoot(dx * dx + dy2);
        return between(toFixed(d - (p.inner == p.innerEnd ? p.inner : innerAt(p, dx, dy))), toFixed(p.outer - d));
    };
    const Along cuts[2] = {{p.cutX[0] * p.offset + cutAt[0], p.cutX[0]}, {p.cutX[1] * p.offset + cutAt[1], p.cutX[1]}};
    const auto cover = [&](int x) {
        int c = kOne;
        if (p.cuts == 2) {
            int in[2];
            for (int i = 0; i < 2; ++i) {
                in[i] = cuts[i](x - p.column);
                // The pieces of an arc share no pixel: the one that a seam ends has none on it.
                if (p.seam[i]) in[i] = (i == 0 ? in[i] >= 0 : in[i] > 0) ? kOne / 2 : -kOne;
            }
            c = between(in[0], in[1]);
            if (c <= 0) return 0;
        }
        const int b = band(x);
        return c == kOne ? b : (c / 2) * (b / 2) / (kOne / 4);
    };
    // The pixels whose middle lies in a span.
    const int middle = clampUp(-shift, x0, x1);
    const auto side = [&](const Span& span, const Span& within, int lo, int hi) DASH_IN_RAM {
        const Span s = some.with(span), f = all.with(within);
        const int from = clampDown(s.from - shift, lo, hi), to = clampUp(s.to - shift + 1, lo, hi);
        int solidFrom = clampUp(f.from - shift + 0.01f, from, to), solidTo = clampDown(f.to - shift + 0.99f, from, to);
        if (f.to <= f.from || solidTo <= solidFrom) solidFrom = solidTo = to;
        const auto soft = [&](int a, int b) DASH_IN_RAM {
            // Mostly far from the cuts: they take nothing off there.
            const int farFrom = clampUp(all.from - shift + 0.01f, a, b), farTo = clampDown(all.to - shift + 0.99f, farFrom, b);
            for (int x = a; x < farFrom; ++x) put(row[x], p.color, cover(x), p.hard);
            for (int x = farFrom; x < farTo; ++x) put(row[x], p.color, band(x), p.hard);
            for (int x = farTo; x < b; ++x) put(row[x], p.color, cover(x), p.hard);
        };
        soft(from, solidFrom);
        fillRow(row + solidFrom, solidTo - solidFrom, panelColor(p.color));
        soft(solidTo, to);
    };
    if (edge <= 0) {  // no hole in this row
        side({-reach, reach}, {-solid, solid}, x0, x1);
    } else {
        side({-reach, -hole}, {-solid, -edge}, x0, middle);
        side({hole, reach}, {edge, solid}, middle, x1);
    }
}

DASH_IN_RAM void ShapePainter::paintWedge(const Piece& p, int y, int x0, int x1, uint16_t* row) {
    const float dy = float(y) + 0.5f - p.y, shift = 0.5f - p.x;
    const float half = std::max(p.half0, p.half1) + 0.5f;
    const Span s = where(p.slopeX, p.dirY * dy, -0.5f)
                       .with(where(-p.slopeX, p.length - p.dirY * dy, -0.5f))
                       .with(where(-p.slopeY, p.dirX * dy, -half))
                       .with(where(p.slopeY, -p.dirX * dy, -half));
    const int from = clampDown(s.from - shift, x0, x1), to = clampUp(s.to - shift + 1, x0, x1);
    const Along alongAt(p.dirX * p.offset + p.dirY * dy, p.dirX), acrossAt(p.dirX * dy - p.dirY * p.offset, -p.dirY);
    const int length = toFixed(p.length), half0 = toFixed(p.half0), grow = toFixed(p.grow);
    const auto soft = [&](int a, int b) DASH_IN_RAM {
        for (int x = a; x < b; ++x) {
            const int along = alongAt(x - p.column), across = acrossAt(x - p.column);
            int h = half0;
            if (grow != 0) h += int(int64_t(grow) * std::max(0, std::min(length, along)) / kOne);
            const int c = (between(along, length - along) / 2) * (between(h + across, h - across) / 2) / (kOne / 4);
            put(row[x], p.color, c, p.hard);
        }
    };
    // What is all in it, at the narrow end's width.
    const float full = std::min(p.half0, p.half1) - 0.51f;
    int solidFrom = to, solidTo = to;
    if (full > 0) {
        const Span f = where(p.slopeX, p.dirY * dy, 0.51f)
                           .with(where(-p.slopeX, p.length - p.dirY * dy, 0.51f))
                           .with(where(-p.slopeY, p.dirX * dy, -full))
                           .with(where(p.slopeY, -p.dirX * dy, -full));
        solidFrom = clampUp(f.from - shift, from, to);
        solidTo = clampDown(f.to - shift + 1, solidFrom, to);
    }
    soft(from, solidFrom);
    fillRow(row + solidFrom, solidTo - solidFrom, panelColor(p.color));
    soft(solidTo, to);
}

void ShapePainter::begin(const Rect& part, Part& in) const {
    in.clear();
    for (const Piece& p : pieces_) {
        const Rect box = intersection(p.box, part);
        if (!box.empty()) in.push_back({&p, box});
    }
}

DASH_IN_RAM void ShapePainter::paintRow(const Part& in, int y, uint16_t* row) {
    for (const Near& n : in) {
        if (y < n.box.y || y >= n.box.bottom()) continue;
        if (n.piece->wedge) paintWedge(*n.piece, y, n.box.x, n.box.right(), row);
        else paintRing(*n.piece, y, n.box.x, n.box.right(), row);
    }
}

// ---- what changed ------------------------------------------------------------------------

void AreaGrid::begin(int16_t w, int16_t h) {
    whole_ = Rect{0, 0, w, h};
    cellW_ = 16 * ((w + 511) / 512);
    rows_.assign(size_t((h + kCellH - 1) / kCellH), 0);
}

void AreaGrid::add(const Rect& area) {
    const Rect r = intersection(area, whole_);
    if (r.empty()) return;
    const int first = r.x / cellW_, last = (r.right() - 1) / cellW_;
    const uint32_t cells = (last - first >= 31 ? 0xFFFFFFFFu : (1u << (last - first + 1)) - 1) << first;
    for (int y = r.y / kCellH; y <= (r.bottom() - 1) / kCellH; ++y) rows_[size_t(y)] |= cells;
}

void AreaGrid::add(float left, float top, float right, float bottom) {
    const int x0 = clampDown(left - 1, 0, whole_.w), y0 = clampDown(top - 1, 0, whole_.h);
    const int x1 = clampUp(right + 1, 0, whole_.w), y1 = clampUp(bottom + 1, 0, whole_.h);
    add(Rect{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)});
}

void AreaGrid::take(std::vector<Rect>& out) {
    constexpr size_t kPartCost = 250;  // in pixels: drawing and sending somewhere else as well
    out.clear();
    const auto together = [](const Rect& a, const Rect& b) { return betterTogether(a, b, kPartCost); };
    for (size_t y = 0; y < rows_.size(); ++y) {
        uint32_t row = std::exchange(rows_[y], 0);
        for (int i = 0; row != 0; ++i, row >>= 1) {
            if (!(row & 1)) continue;
            const int first = i;
            for (; (row & 1) && i < 32; ++i) row >>= 1;
            const Rect run = intersection(Rect{int16_t(first * cellW_), int16_t(int(y) * kCellH), int16_t((i - first) * cellW_), kCellH}, whole_);
            const auto near = std::find_if(out.rbegin(), out.rend(), [&](const Rect& r) { return together(r, run); });
            if (near != out.rend()) *near = unite(*near, run);
            else out.push_back(run);
            if (row == 0) break;
        }
    }
    mergeRectsIf(out, together);
}

namespace {

// A band between two angles, in short pieces: a box around a long one is mostly empty.
void addBand(AreaGrid& grid, const GaugeShape& s, float a0, float a1) {
    constexpr float kPiece = 15;
    const int n = std::max(1, int(std::ceil((a1 - a0) / kPiece)));
    const float inner = std::min(s.r1, s.r2);
    const auto at = [&](int i, float r, float& x, float& y) {
        const float a = (a0 + (a1 - a0) * float(i) / float(n)) * kPi / 180;
        x = s.x + std::cos(a) * r;
        y = s.y + std::sin(a) * r;
    };
    const float bulge = s.r0 * (1 - std::cos(kPiece / 2 * kPi / 180));  // of the outer edge between the ends
    for (int i = 0; i < n; ++i) {
        float x[4], y[4];
        at(i, s.r0, x[0], y[0]);
        at(i, inner, x[1], y[1]);
        at(i + 1, s.r0, x[2], y[2]);
        at(i + 1, inner, x[3], y[3]);
        const auto xs = std::minmax_element(x, x + 4), ys = std::minmax_element(y, y + 4);
        grid.add(*xs.first - bulge, *ys.first - bulge, *xs.second + bulge, *ys.second + bulge);
    }
}

// What of a disc lies between two heights.
void addSlice(AreaGrid& grid, const GaugeShape& s, float y0, float y1) {
    y0 = std::max(y0, s.y - s.r);
    y1 = std::min(y1, s.y + s.r);
    if (y1 <= y0) return;
    const float near = s.y < y0 ? y0 - s.y : (s.y > y1 ? s.y - y1 : 0);
    const float half = fastRoot(s.r * s.r - near * near) + 1;
    grid.add(s.x - half, y0, s.x + half, y1);
}

bool sameLine(const GaugeShape& a, const GaugeShape& b) {
    return a.x == b.x && a.y == b.y && a.x1 == b.x1 && a.y1 == b.y1 && a.t0 == b.t0 && a.t1 == b.t1;
}

}  // namespace

void addShape(AreaGrid& grid, const GaugeShape& s) {
    switch (s.kind) {
        case GaugeShape::Kind::Arc: addBand(grid, s, s.a0, s.a1); break;
        case GaugeShape::Kind::Disc: addSlice(grid, s, s.cut ? s.y0 : s.y - s.r, s.cut ? s.y1 : s.y + s.r); break;
        case GaugeShape::Kind::Line: {
            const float room = std::max(s.t0, s.t1);
            grid.add(std::min(s.x, s.x1) - room, std::min(s.y, s.y1) - room, std::max(s.x, s.x1) + room, std::max(s.y, s.y1) + room);
            break;
        }
        default: break;
    }
}

void addShapeChange(AreaGrid& grid, const GaugeShape& from, const GaugeShape& to) {
    if (from.kind == to.kind && from.color == to.color && from.x == to.x && from.y == to.y) {
        if (to.kind == GaugeShape::Kind::Arc && from.r0 == to.r0 && from.r1 == to.r1) {
            // The same band, longer or shorter. One that gets thicker must do so at the same pace.
            const auto pace = [](const GaugeShape& s) { return (s.r2 - s.r1) / std::max(0.01f, s.a1 - s.a0); };
            if (from.a0 == to.a0 && std::fabs(pace(from) - pace(to)) < 0.002f) {
                if (from.a1 != to.a1) addBand(grid, to.a1 > from.a1 ? to : from, std::min(from.a1, to.a1), std::max(from.a1, to.a1));
                return;
            }
            if (from.a1 == to.a1 && from.r1 == from.r2 && to.r1 == to.r2) {
                addBand(grid, to, std::min(from.a0, to.a0), std::max(from.a0, to.a0));
                return;
            }
        }
        if (to.kind == GaugeShape::Kind::Disc && from.r == to.r && !from.cut && !to.cut) return;
        if (to.kind == GaugeShape::Kind::Disc && from.r == to.r && from.cut && to.cut) {
            if (from.y0 != to.y0) addSlice(grid, to, std::min(from.y0, to.y0), std::max(from.y0, to.y0));
            if (from.y1 != to.y1) addSlice(grid, to, std::min(from.y1, to.y1), std::max(from.y1, to.y1));
            return;
        }
        if (to.kind == GaugeShape::Kind::Line) {
            if (sameLine(from, to)) return;
            if (from.flat && to.flat && to.x == to.x1 && from.x1 == to.x1 && from.t0 == to.t0 && from.t1 == to.t1 && to.t0 == to.t1) {
                // An upright bar with another end.
                grid.add(to.x - to.t0, std::min(from.y1, to.y1), to.x + to.t0, std::max(from.y1, to.y1));
                return;
            }
        }
    }
    addShape(grid, from);
    addShape(grid, to);
}

// ---- texts -------------------------------------------------------------------------------

bool PlacedText::operator==(const PlacedText& o) const {
    return x == o.x && baseline == o.baseline && w == o.w && size == o.size && color == o.color && unitColor == o.unitColor &&
           text == o.text && unit == o.unit;
}

Rect PlacedText::box() const {
    const int up = int(std::ceil(size * 0.85f)) + 1, down = int(std::ceil(size * 0.27f)) + 1;
    const int side = int(size * 0.08f) + 2;  // a letter may stick out of its width
    return Rect{int16_t(x - side), int16_t(baseline - up), int16_t(w + 2 * side), int16_t(up + down)};
}

PlacedText placeText(TextPainter& painter, const GaugeText& at, const std::string& text, const std::string& unit,
                     const std::string& widest, const std::string& widestUnit) {
    PlacedText t;
    t.text = text;
    t.unit = unit;
    t.size = at.size;
    const int most = std::max(painter.width(widest, widestUnit.empty() ? unit : widestUnit, at.size), painter.width(text, unit, at.size));
    if (float(most) > at.room && most > 0) t.size = at.size * at.room / float(most);
    t.w = int16_t(painter.width(text, unit, t.size));
    t.x = int16_t(std::lround(at.x - float(t.w) / 2));
    t.baseline = int16_t(std::lround(at.baseline));
    return t;
}

// ---- the gauge ---------------------------------------------------------------------------

PlateTurn::PlateTurn(const PlateCanvas& c) {
    // The first pixel of the widget on the panel, and which way it goes from there.
    int16_t x0, y0, x1, y1, x2, y2;
    rotatePointToPanel(c.area.x, c.area.y, c.rotation, c.panelW, c.panelH, x0, y0);
    rotatePointToPanel(int16_t(c.area.x + 1), c.area.y, c.rotation, c.panelW, c.panelH, x1, y1);
    rotatePointToPanel(c.area.x, int16_t(c.area.y + 1), c.rotation, c.panelW, c.panelH, x2, y2);
    turned = x1 == x0;
    fromX = x0;
    fromY = y0;
    stepX = turned ? x2 - x0 : x1 - x0;
    stepY = turned ? y1 - y0 : y2 - y0;
}

void PlateScene::begin(const PlateCanvas& canvas, const PlateInks& inks, PlateLayer* layer, SharedWork* help) {
    canvas_ = canvas;
    inks_ = inks;
    help_ = help;
    layer_ = layer;
    if (layer_ != nullptr) layer_->begin(canvas, inks);
    grid_.begin(canvas.area.w, canvas.area.h);
    drawn_ = false;
    begun_ = false;
}

void PlateScene::setDial(const std::vector<GaugeShape>& dial) {
    dial_.prepare(canvas_, inks_, dial);
    drawn_ = false;
}

void PlateScene::findChanges(const std::vector<GaugeShape>& moving, const std::vector<PlacedText>& texts, TextPainter& painter) {
    if (layer_ != nullptr) layer_->takeChanges(grid_);
    if (!drawn_) {
        grid_.add(Rect{0, 0, canvas_.area.w, canvas_.area.h});
        return;
    }
    const size_t both = std::min(moving.size(), moving_.size());
    for (size_t i = 0; i < both; ++i) addShapeChange(grid_, moving_[i], moving[i]);
    for (size_t i = both; i < moving.size(); ++i) addShape(grid_, moving[i]);
    for (size_t i = both; i < moving_.size(); ++i) addShape(grid_, moving_[i]);

    const size_t known = std::min(texts.size(), texts_.size());
    for (size_t i = 0; i < known; ++i) {
        const PlacedText &from = texts_[i], &to = texts[i];
        if (from == to) continue;
        Rect box = unite(from.box(), to.box());
        PlacedText same = to;
        same.text = from.text;
        if (same == from) {  // in the same place: from the first character that differs
            size_t n = 0;
            while (n < to.text.size() && n < from.text.size() && to.text[n] == from.text[n]) ++n;
            const int skip = painter.width(to.text.substr(0, n), "", to.size) - int(to.size * 0.08f) - 2;
            if (skip > 0) box = Rect{int16_t(box.x + skip), box.y, int16_t(box.w - skip), box.h};
        }
        grid_.add(box);
    }
    for (size_t i = known; i < texts.size(); ++i) grid_.add(texts[i].box());
    for (size_t i = known; i < texts_.size(); ++i) grid_.add(texts_[i].box());
}

Rect PlateScene::onPanel(const Rect& part) const {
    return intersection(rotateToPanel(offsetRect(part, canvas_.area.x, canvas_.area.y), canvas_.rotation, canvas_.panelW, canvas_.panelH),
                        canvas_.pixels.area);
}

// The dial and what moves over it, in a part of the panel.
void PlateScene::paint(const Rect& part, Brush& brush, SparseBlock* seen) const {
    if (part.empty()) return;
    dial_.begin(part, brush.dial);
    front_.begin(part, brush.front);
    brush.row.resize(size_t(part.w));
    uint16_t* const row = brush.row.data() - part.x;
    for (int y = part.y; y < part.bottom(); ++y) {
        fillRow(brush.row.data(), part.w, panelColor(inks_.nothing));
        ShapePainter::paintRow(brush.dial, y, row);
        ShapePainter::paintRow(brush.front, y, row);
        if (layer_ != nullptr) layer_->paintRow(y, part.x, part.right(), row);
        if (seen != nullptr) seen->putRow(y, part.x, part.right(), row, fresh_);
        else std::memcpy(canvas_.pixels.at(part.x, y), brush.row.data(), brush.row.size() * sizeof(uint16_t));
    }
}

// All that changed, in bands that both cores take from. A band has all there is in its rows, as `seen` is kept
// by row.
void PlateScene::cutInBands() {
    parts_.clear();
    Rect all;
    int pixels = 0;
    for (const Rect& r : changed_) {
        const Rect part = onPanel(r);
        if (part.empty()) continue;
        parts_.push_back(part);
        all = unite(all, part);
        pixels += int(part.w) * part.h;
    }
    bands_.assign(1, all.y);
    for (int y = all.y, count = 0; y + 1 < all.bottom() && pixels > kBandPixels; ++y) {
        for (const Rect& r : parts_) count += y >= r.y && y < r.bottom() ? r.w : 0;
        if (count < kBandPixels) continue;
        bands_.push_back(int16_t(y + 1));
        count = 0;
    }
    bands_.push_back(all.bottom());
}

void PlateScene::paintBand(size_t i, int by, SparseBlock* seen) {
    for (const Rect& r : parts_) {
        const int top = std::max(r.y, bands_[i]), bottom = std::min<int>(r.bottom(), bands_[i + 1]);
        if (bottom > top) paint(Rect{r.x, int16_t(top), r.w, int16_t(bottom - top)}, brushes_[by], seen);
    }
}

void PlateScene::drawText(size_t i, TextPainter& painter, SparseBlock* seen) {
    const Rect& clip = newTexts_[i].clip;
    painter.draw(texts_[newTexts_[i].i], clip);
    if (seen != nullptr) eachBand(help_, onPanel(clip), [seen](const Rect& band) { seen->look(band); });
}

const std::vector<Rect>& PlateScene::prepare(std::vector<GaugeShape>& moving, std::vector<PlacedText>& texts, TextPainter& painter) {
    for (const GaugeShape& s : moving) {
        if (s.kind != GaugeShape::Kind::Text) continue;
        PlacedText t;
        t.text = s.text;
        t.size = s.size;
        t.w = int16_t(painter.width(s.text, "", s.size));
        t.x = int16_t(std::lround(s.x - float(t.w) / 2));
        t.baseline = int16_t(std::lround(s.y + s.size * 0.36f));  // half the height of a digit
        t.color = t.unitColor = toRgb565(s.color);
        texts.push_back(std::move(t));
    }
    findChanges(moving, texts, painter);
    grid_.take(changed_);
    cutInBands();
    newTexts_.clear();
    if (!changed_.empty()) {
        front_.prepare(canvas_, inks_, moving);
        // Once for all parts: over what it was already it gives the same pixels again.
        for (size_t i = 0; i < texts.size(); ++i) {
            Rect clip;
            for (const Rect& r : changed_) clip = unite(clip, intersection(r, texts[i].box()));
            if (!clip.empty()) newTexts_.push_back({i, clip});
        }
    }
    std::swap(moving_, moving);
    std::swap(texts_, texts);
    drawn_ = true;
    fresh_ = !std::exchange(begun_, true);
    return changed_;
}

const std::vector<Rect>& PlateScene::draw(std::vector<GaugeShape>& moving, std::vector<PlacedText>& texts, TextPainter& painter,
                                          SparseBlock* seen) {
    prepare(moving, texts, painter);
    eachPiece(help_, bands(), [this, seen](size_t i, int by) { paintBand(i, by, seen); });
    for (size_t i = 0; i < newTexts(); ++i) drawText(i, painter, seen);
    return changed_;
}

}  // namespace dash
