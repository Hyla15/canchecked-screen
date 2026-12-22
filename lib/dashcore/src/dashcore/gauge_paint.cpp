#include "gauge_paint.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "layout.h"

#include "fast_code.h"

namespace dash {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kFar = 1e6f;

float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

// How much of a pixel lies between two edges, `before` and `after` its middle.
float between(float before, float after) { return clamp01(std::min(0.5f, before) + std::min(0.5f, after)); }

// The angle of (x, y) in turns of 2 pi, from -pi to pi: within 0.00002 of std::atan2, in a tenth of
// its time.
float angleOf(float y, float x) {
    const float ax = std::fabs(x), ay = std::fabs(y);
    const float big = std::max(ax, ay);
    if (big == 0) return 0;
    const float z = std::min(ax, ay) / big, z2 = z * z;
    float a = z * (0.99997726f + z2 * (-0.33262347f + z2 * (0.19354346f + z2 * (-0.11643287f + z2 * (0.05265332f - z2 * 0.01172120f)))));
    if (ay > ax) a = kPi / 2 - a;
    if (x < 0) a = kPi - a;
    return y < 0 ? -a : a;
}

// Gives a pixel the share of `color` that the shape covers of it.
void put(uint16_t& px, uint16_t color, float cover, bool hard) {
    if (hard) {
        if (cover >= 0.5f) px = panelColor(color);
        return;
    }
    const uint32_t share = uint32_t(cover * float(kWholeShare) + 0.5f);
    if (share >= kWholeShare) px = panelColor(color);
    else if (share > 0) px = panelColor(blendColor(panelColor(px), color, share));
}

// A stretch of a row.
struct Span {
    float from, to;
    Span with(const Span& o) const { return {std::max(from, o.from), std::min(to, o.to)}; }
};

// Where a * dx + b >= at, for dx along a row.
Span where(float a, float b, float at) {
    if (std::fabs(a) < 1e-5f) return b >= at ? Span{-kFar, kFar} : Span{kFar, -kFar};
    const float dx = (at - b) / a;
    return a > 0 ? Span{dx, kFar} : Span{-kFar, dx};
}

float rootOf(float v) { return v > 0 ? std::sqrt(v) : 0; }

int clampTo(float v, int lo, int hi) { return v <= float(lo) ? lo : (v >= float(hi) ? hi : int(v)); }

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
    pixels_ = canvas.pixels;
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
    const Rect& in = pixels_.area;
    const int x0 = clampTo(std::floor(left - 1), in.x, in.right()), y0 = clampTo(std::floor(top - 1), in.y, in.bottom());
    const int x1 = clampTo(std::ceil(right + 1), in.x, in.right()), y1 = clampTo(std::ceil(bottom + 1), in.y, in.bottom());
    p.box = Rect{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)};
    if (!p.box.empty()) pieces_.push_back(p);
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
    p.inner = p.innerEnd = -kFar;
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
    p.half0 = s.t0;
    p.half1 = s.t1;
    const float w0 = std::fabs(p.dirY) * s.t0, h0 = std::fabs(p.dirX) * s.t0;
    const float w1 = std::fabs(p.dirY) * s.t1, h1 = std::fabs(p.dirX) * s.t1;
    add(p, std::min(p.x - w0, x1 - w1), std::min(p.y - h0, y1 - h1), std::max(p.x + w0, x1 + w1), std::max(p.y + h0, y1 + h1));
}

// The inner radius in the direction of (dx, dy).
float ShapePainter::innerAt(const Piece& p, float dx, float dy) {
    float a = angleOf(p.startX * dy - p.startY * dx, p.startX * dx + p.startY * dy);
    if (a < (p.sweep - 2 * kPi) / 2) a += 2 * kPi;  // more than half the gap before the start
    return p.inner + (p.innerEnd - p.inner) * clamp01(a / p.sweep);
}

// A row of a ring: on both sides of the hole what is only partly in it, and in between at once what
// is all in it.
void ShapePainter::paintRing(const Piece& p, int y, int x0, int x1, uint16_t* row) {
    const float dy = float(y) + 0.5f - p.y;
    const float dy2 = dy * dy;
    const float outer = p.outer + 0.5f, full = p.outer - 0.5f;
    if (outer * outer <= dy2) return;
    const float inMin = std::min(p.inner, p.innerEnd) - 0.5f, inMax = std::max(p.inner, p.innerEnd) + 0.5f;
    const float reach = rootOf(outer * outer - dy2);
    const float solid = full > 0 && full * full > dy2 ? rootOf(full * full - dy2) : -1;
    const float hole = inMin > 0 ? rootOf(inMin * inMin - dy2) : 0;
    const float edge = inMax > 0 ? rootOf(inMax * inMax - dy2) : 0;
    Span some{-kFar, kFar}, all{-kFar, kFar};
    float cutAt[2] = {};
    for (int i = 0; i < p.cuts; ++i) {
        cutAt[i] = p.cutY[i] * dy - p.cutAt[i];
        some = some.with(where(p.cutX[i], cutAt[i], p.seam[i] ? -0.01f : -0.5f));
        all = all.with(where(p.cutX[i], cutAt[i], p.seam[i] ? 0.01f : 0.5f));
    }
    const auto cover = [&](float dx) {
        const float d = std::sqrt(dx * dx + dy2);
        float c = 1;
        if (p.cuts == 2) {
            float in[2];
            for (int i = 0; i < 2; ++i) {
                in[i] = p.cutX[i] * dx + cutAt[i];
                // The pieces of an arc share no pixel: the one that a seam ends has none on it.
                if (p.seam[i]) in[i] = (i == 0 ? in[i] >= 0 : in[i] > 0) ? 0.5f : -kFar;
            }
            c = between(in[0], in[1]);
            if (c <= 0) return 0.0f;
        }
        const float inner = p.inner == p.innerEnd ? p.inner : innerAt(p, dx, dy);
        return c * between(d - inner, p.outer - d);
    };
    // The pixels whose middle lies in a span: pixel x is at x + shift.
    const float shift = 0.5f - p.x;
    const int middle = clampTo(std::ceil(-shift), x0, x1);
    const auto side = [&](const Span& span, const Span& within, int lo, int hi) {
        const Span s = some.with(span), f = all.with(within);
        const int from = clampTo(std::floor(s.from - shift), lo, hi), to = clampTo(std::ceil(s.to - shift) + 1, lo, hi);
        int solidFrom = clampTo(std::ceil(f.from - shift + 0.01f), from, to), solidTo = clampTo(std::floor(f.to - shift - 0.01f) + 1, from, to);
        if (f.to <= f.from || solidTo <= solidFrom) solidFrom = solidTo = to;
        for (int x = from; x < solidFrom; ++x) put(row[x], p.color, cover(float(x) + shift), p.hard);
        std::fill(row + solidFrom, row + solidTo, panelColor(p.color));
        for (int x = solidTo; x < to; ++x) put(row[x], p.color, cover(float(x) + shift), p.hard);
    };
    if (edge <= 0) {  // no hole in this row
        side({-reach, reach}, {-solid, solid}, x0, x1);
    } else {
        side({-reach, -hole}, {-solid, -edge}, x0, middle);
        side({hole, reach}, {edge, solid}, middle, x1);
    }
}

void ShapePainter::paintWedge(const Piece& p, int y, int x0, int x1, uint16_t* row) {
    const float dy = float(y) + 0.5f - p.y, shift = 0.5f - p.x;
    const float half = std::max(p.half0, p.half1) + 0.5f;
    const Span s = where(p.dirX, p.dirY * dy, -0.5f)
                       .with(where(-p.dirX, p.length - p.dirY * dy, -0.5f))
                       .with(where(-p.dirY, p.dirX * dy, -half))
                       .with(where(p.dirY, -p.dirX * dy, -half));
    const int from = clampTo(std::floor(s.from - shift), x0, x1), to = clampTo(std::ceil(s.to - shift) + 1, x0, x1);
    const float widen = (p.half1 - p.half0) / p.length;
    for (int x = from; x < to; ++x) {
        const float dx = float(x) + shift;
        const float along = p.dirX * dx + p.dirY * dy, across = p.dirX * dy - p.dirY * dx;
        const float h = p.half0 + widen * std::max(0.0f, std::min(p.length, along));
        put(row[x], p.color, between(along, p.length - along) * between(h + across, h - across), p.hard);
    }
}

void ShapePainter::paint(const Rect& part) const {
    for (const Piece& p : pieces_) {
        const Rect r = intersection(p.box, part);
        for (int y = r.y; y < r.bottom(); ++y) {
            uint16_t* const row = pixels_.at(0, y);  // row[x]: the pixel at (x, y)
            if (p.wedge) paintWedge(p, y, r.x, r.right(), row);
            else paintRing(p, y, r.x, r.right(), row);
        }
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
    const int x0 = clampTo(std::floor(left - 1), 0, whole_.w), y0 = clampTo(std::floor(top - 1), 0, whole_.h);
    const int x1 = clampTo(std::ceil(right + 1), 0, whole_.w), y1 = clampTo(std::ceil(bottom + 1), 0, whole_.h);
    add(Rect{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)});
}

void AreaGrid::take(std::vector<Rect>& out) {
    constexpr size_t kPartCost = 1500;  // in pixels: drawing and sending somewhere else as well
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
    const float half = rootOf(s.r * s.r - near * near) + 1;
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

void PlateScene::begin(const PlateCanvas& canvas, const PlateInks& inks) {
    canvas_ = canvas;
    inks_ = inks;
    grid_.begin(canvas.area.w, canvas.area.h);
    drawn_ = false;
}

void PlateScene::setDial(const std::vector<GaugeShape>& dial) {
    dial_.prepare(canvas_, inks_, dial);
    drawn_ = false;
}

void PlateScene::findChanges(const std::vector<GaugeShape>& moving, const std::vector<PlacedText>& texts, TextPainter& painter) {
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

const std::vector<Rect>& PlateScene::draw(std::vector<GaugeShape>& moving, std::vector<PlacedText>& texts, TextPainter& painter) {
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
    if (!changed_.empty()) {
        front_.prepare(canvas_, inks_, moving);
        for (const Rect& r : changed_) {
            const Rect part = intersection(rotateToPanel(offsetRect(r, canvas_.area.x, canvas_.area.y), canvas_.rotation, canvas_.panelW, canvas_.panelH),
                                           canvas_.pixels.area);
            for (int y = part.y; y < part.bottom(); ++y) std::fill_n(canvas_.pixels.at(part.x, y), part.w, panelColor(inks_.nothing));
            dial_.paint(part);
            front_.paint(part);
        }
        // Once for all parts: over what it was already it gives the same pixels again.
        for (const PlacedText& t : texts) {
            Rect clip;
            for (const Rect& r : changed_) clip = unite(clip, intersection(r, t.box()));
            if (!clip.empty()) painter.draw(t, clip);
        }
    }
    std::swap(moving_, moving);
    std::swap(texts_, texts);
    drawn_ = true;
    return changed_;
}

}  // namespace dash
