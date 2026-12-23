#include "pixels.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#include "fast_code.h"

namespace dash {
namespace {

// Two pixels of a row, read at once.
using PixelPair = uint32_t __attribute__((may_alias));

// The colours of `count` pixels, each N times. The compiler writes the inner loop out: a jump
// takes this processor longer than a pixel.
template <int N>
void repeatPixels(uint16_t* d, const uint8_t* s, int count, const uint16_t* palette) {
    for (; count > 0; --count, d += N) {
        const uint16_t color = palette[*s++];
#pragma GCC unroll 8
        for (int i = 0; i < N; ++i) d[i] = color;
    }
}

DASH_IN_RAM void repeatPixels(uint16_t* d, const uint8_t* s, int count, const uint16_t* palette, int times) {
    switch (times) {
        case 1: return repeatPixels<1>(d, s, count, palette);
        case 2: return repeatPixels<2>(d, s, count, palette);
        case 3: return repeatPixels<3>(d, s, count, palette);
        case 4: return repeatPixels<4>(d, s, count, palette);
        case 5: return repeatPixels<5>(d, s, count, palette);
        default:
            for (; count > 0; --count, d += times) std::fill_n(d, times, palette[*s++]);
    }
}

// Lays `count` pixels of a row over others.
DASH_IN_RAM void layRow(uint16_t* d, const uint16_t* s, int count, uint16_t seeThrough) {
    const auto lay = [seeThrough](uint16_t* to, uint16_t color) {
        if (color != seeThrough) *to = color;
    };
    if (count > 0 && (reinterpret_cast<uintptr_t>(s) & 2) != 0) {  // not where a pair starts
        lay(d++, *s++);
        --count;
    }
    const PixelPair nothing = PixelPair(seeThrough) << 16 | seeThrough;
    for (int pairs = count / 2; pairs > 0; --pairs, s += 2, d += 2) {
        if (*reinterpret_cast<const PixelPair*>(s) == nothing) continue;
        lay(d, s[0]);
        lay(d + 1, s[1]);
    }
    if (count & 1) lay(d, *s);
}

}  // namespace

DASH_IN_RAM void fillRow(uint16_t* d, int count, uint16_t color) {
    if (count <= 0) return;
    if ((reinterpret_cast<uintptr_t>(d) & 2) != 0) {
        *d++ = color;
        --count;
    }
    const PixelPair both = PixelPair(color) << 16 | color;
    int pairs = count / 2;
    for (; pairs >= 4; pairs -= 4, d += 8) {
        PixelPair* const to = reinterpret_cast<PixelPair*>(d);
        to[0] = both;
        to[1] = both;
        to[2] = both;
        to[3] = both;
    }
    for (; pairs > 0; --pairs, d += 2) *reinterpret_cast<PixelPair*>(d) = both;
    if (count & 1) *d = color;
}

namespace {

// A veil as it goes over a pixel, worked out before a row of them.
class VeilPaint {
public:
    explicit VeilPaint(const Veil& v) : color_(v.color), rest_(kWholeShare - v.share) {
        const uint32_t c = panelColor(v.color);
        over_ = ((c | c << 16) & kParts) * v.share + 0x02008010;
    }
    uint16_t on(uint16_t under) const {
        if (rest_ == 0) return color_;
        const uint32_t u = panelColor(under);
        const uint32_t r = ((((u | u << 16) & kParts) * rest_ + over_) >> 5) & kParts;
        return panelColor(uint16_t(r | r >> 16));
    }
    void lay(uint16_t* d, int count) const {
        if (rest_ == kWholeShare) return;
        if (rest_ == 0) return fillRow(d, count, color_);
        for (; count > 0; --count, ++d) *d = on(*d);
    }

private:
    static constexpr uint32_t kParts = 0x07E0F81F;  // blendColor()
    uint16_t color_;
    uint32_t rest_;
    uint32_t over_;
};

// Whether any of `count` pixels has another colour than `color`.
bool hasOther(const uint16_t* s, int count, uint16_t color) {
    if (count > 0 && (reinterpret_cast<uintptr_t>(s) & 2) != 0) {  // not where a pair starts
        if (*s++ != color) return true;
        --count;
    }
    const PixelPair two = PixelPair(color) << 16 | color;
    const PixelPair* p = reinterpret_cast<const PixelPair*>(s);
    for (; count >= 8; count -= 8, p += 4) {
        if (((p[0] ^ two) | (p[1] ^ two) | (p[2] ^ two) | (p[3] ^ two)) != 0) return true;
    }
    s = reinterpret_cast<const uint16_t*>(p);
    for (; count > 0; --count) {
        if (*s++ != color) return true;
    }
    return false;
}

// Which side of a direction from the origin a place lies on: 0 or more is clockwise of it, up to
// half a turn (y points down).
float clockwiseOf(float dirX, float dirY, float x, float y) { return dirX * y - dirY * x; }

// Cuts the pixels [x0, x1) of a row to those clockwise of a direction from (cx, ...), or to the
// others. `y`: the middle of the row, from the origin.
void cutRow(int& x0, int& x1, float cx, float y, float dirX, float dirY, bool clockwise) {
    if (dirY == 0) {  // along the row: all of it, or nothing
        if ((clockwiseOf(dirX, dirY, 0, y) >= 0) != clockwise) x1 = x0;
        return;
    }
    // Where the direction crosses the row, as a pixel; far beside the screen when nearly level.
    constexpr float kFar = 8192;
    const float at = std::max(-kFar, std::min(kFar, dirX * y / dirY)) + cx - 0.5f;
    if (dirY < 0) {
        const int first = int(std::ceil(at));
        if (clockwise) x0 = std::max(x0, first);
        else x1 = std::min(x1, first);
    } else {
        const int end = int(std::floor(at)) + 1;
        if (clockwise) x1 = std::min(x1, end);
        else x0 = std::max(x0, end);
    }
}

}  // namespace

void fillPixels(const PixelBlock& dst, uint16_t color) {
    const size_t count = size_t(dst.area.w) * dst.area.h;
    if ((color >> 8) == (color & 0xFF)) {  // black, mostly: three times as fast
        std::memset(dst.px, color & 0xFF, count * 2);
    } else {
        fillRow(dst.px, int(count), color);
    }
}

void copyPixels(const PixelBlock& dst, const PixelBlock& src, const Rect& r) {
    const Rect c = intersection(intersection(dst.area, src.area), r);
    for (int y = c.y; y < c.bottom(); ++y) std::memcpy(dst.at(c.x, y), src.at(c.x, y), size_t(c.w) * 2);
}

void layPixels(const PixelBlock& dst, const PixelBlock& src, uint16_t seeThrough) {
    const Rect c = intersection(dst.area, src.area);
    for (int y = c.y; y < c.bottom(); ++y) layRow(dst.at(c.x, y), src.at(c.x, y), c.w, seeThrough);
}

// A cell is 16 pixels, a line of the processor's cache, or more of those in a wide block.
SparseBlock::SparseBlock(const PixelBlock& block, uint16_t seeThrough)
    : block_(block), seeThrough_(seeThrough), cell_(16 * ((block.area.w + 511) / 512)), filled_(size_t(block.area.h), 0) {
    for (Veil& v : veils_) v.ink = seeThrough;
}

void SparseBlock::setVeil(size_t i, const Veil& veil) {
    if (i == 0 && veil.ink != veils_[0].ink) plain_.assign(veil.ink == seeThrough_ ? 0 : filled_.size(), 0);
    veils_[i] = veil;
}

// What there is in cell `i` of row y, with its pixels in `px`. False when all of it is one of the colours that
// are known, and was already.
DASH_IN_RAM bool SparseBlock::lookAtCell(int y, int i, const uint16_t* px) {
    const size_t row = size_t(y - block_.area.y);
    const uint32_t bit = 1u << i;
    const int count = std::min(cell_, block_.area.w - i * cell_);
    const uint16_t first = px[0];
    const bool even = !hasOther(px, count, first);
    const bool filled = !even || first != seeThrough_;
    const bool same = bool(filled_[row] & bit) == filled;
    filled_[row] = (filled_[row] & ~bit) | (filled ? bit : 0);
    if (plain_.empty()) return filled || !same;
    const bool plain = filled && even && first == veils_[0].ink;
    const bool samePlain = bool(plain_[row] & bit) == plain;
    plain_[row] = (plain_[row] & ~bit) | (plain ? bit : 0);
    return !same || !samePlain || (filled && !plain);
}

void SparseBlock::look(const Rect& area) {
    const Rect c = intersection(area, block_.area);
    if (c.empty()) return;
    const int first = cellAt(c.x), last = cellAt(c.right() - 1);
    for (int y = c.y; y < c.bottom(); ++y) {
        for (int i = first; i <= last; ++i) lookAtCell(y, i, block_.at(block_.area.x + i * cell_, y));
    }
}

void SparseBlock::clear(const Rect& area) {
    const Rect c = intersection(area, block_.area);
    if (c.empty()) return;
    const int first = cellAt(c.x), last = cellAt(c.right() - 1);
    for (int y = c.y; y < c.bottom(); ++y) {
        const size_t row = size_t(y - block_.area.y);
        for (int i = first; i <= last; ++i) {
            if (!(filled_[row] >> i & 1)) continue;
            const int x = block_.area.x + i * cell_, end = std::min<int>(x + cell_, block_.area.right());
            const int from = std::max<int>(x, c.x), to = std::min<int>(end, c.right());
            fillRow(block_.at(from, y), to - from, seeThrough_);
            if (from > x || to < end) {
                lookAtCell(y, i, block_.at(x, y));
            } else {
                filled_[row] &= ~(1u << i);
                if (!plain_.empty()) plain_[row] &= ~(1u << i);
            }
        }
    }
}

DASH_IN_RAM void SparseBlock::putRow(int y, int x0, int x1, const uint16_t* row, bool fresh) {
    x0 = std::max<int>(x0, block_.area.x);
    x1 = std::min<int>(x1, block_.area.right());
    if (x1 <= x0 || y < block_.area.y || y >= block_.area.bottom()) return;
    const auto write = [&](int from, int to) {
        if (to > from) std::memcpy(block_.at(from, y), row + from, size_t(to - from) * sizeof(uint16_t));
    };
    int from = x0;  // what was looked at, but not written yet
    for (int i = cellAt(x0), last = cellAt(x1 - 1); i <= last; ++i) {
        const int x = block_.area.x + i * cell_, end = std::min<int>(x + cell_, block_.area.right());
        if (x < x0 || end > x1) {  // the rest of the cell is only in the block
            write(from, std::min(end, x1));
            from = std::min(end, x1);
            lookAtCell(y, i, block_.at(x, y));
        } else if (!lookAtCell(y, i, row + x) && !fresh) {
            write(from, x);
            from = end;
        }
    }
    write(from, x1);
}

// As layOver(), with the veils.
DASH_IN_RAM void SparseBlock::layVeiled(const PixelBlock& dst) const {
    const Rect c = intersection(dst.area, block_.area);
    const VeilPaint first(veils_[0]), second(veils_[1]);
    const uint16_t nothing = seeThrough_, ink0 = veils_[0].ink, ink1 = veils_[1].ink;
    const PixelPair nothings = PixelPair(nothing) << 16 | nothing, plate = PixelPair(ink0) << 16 | ink0;
    for (int y = c.y; y < c.bottom(); ++y) {
        const uint32_t row = filled_[size_t(y - block_.area.y)];
        const uint32_t plain = plain_.empty() ? 0 : plain_[size_t(y - block_.area.y)];
        for (int i = 0; i < 32 && (row >> i) != 0;) {
            if (!(row >> i & 1)) {
                ++i;
                continue;
            }
            const int from = block_.area.x + i * cell_;
            const bool only = plain >> i & 1;
            while (i < 32 && (row >> i & 1) && bool(plain >> i & 1) == only) ++i;
            const int x = std::max<int>(c.x, from);
            const int end = std::min<int>(c.right(), block_.area.x + i * cell_);
            if (end <= x) continue;
            uint16_t* d = dst.at(x, y);
            if (only) {
                first.lay(d, end - x);
                continue;
            }
            const uint16_t* s = block_.at(x, y);
            const auto lay = [&](uint16_t* to, uint16_t color) __attribute__((always_inline)) {
                if (color == nothing) return;
                *to = color == ink0 ? first.on(*to) : (color == ink1 ? second.on(*to) : color);
            };
            int count = end - x;
            if ((reinterpret_cast<uintptr_t>(s) & 2) != 0) {
                lay(d++, *s++);
                --count;
            }
            for (; count >= 2; count -= 2, s += 2, d += 2) {
                const PixelPair both = *reinterpret_cast<const PixelPair*>(s);
                if (both == nothings) continue;
                if (both == plate) {  // most of them
                    d[0] = first.on(d[0]);
                    d[1] = first.on(d[1]);
                    continue;
                }
                lay(d, s[0]);
                lay(d + 1, s[1]);
            }
            if (count > 0) lay(d, *s);
        }
    }
}

DASH_IN_RAM void SparseBlock::layOver(const PixelBlock& dst) const {
    if (veils_[0].ink != seeThrough_ || veils_[1].ink != seeThrough_) return layVeiled(dst);
    const Rect c = intersection(dst.area, block_.area);
    for (int y = c.y; y < c.bottom(); ++y) {
        const uint32_t row = filled_[size_t(y - block_.area.y)];
        for (int i = 0; i < 32 && (row >> i) != 0; ++i) {
            if (!(row >> i & 1)) continue;
            const int from = block_.area.x + i * cell_;
            while (i < 32 && (row >> i & 1)) ++i;  // cells next to each other at once
            const int x = std::max<int>(c.x, from);
            const int end = std::min<int>(c.right(), block_.area.x + i * cell_);
            if (end > x) layRow(dst.at(x, y), block_.at(x, y), end - x, seeThrough_);
        }
    }
}

InkBlock::InkBlock(const InkPicture& picture) : picture_(picture) {
    if (picture_.px == nullptr || picture_.w <= 0 || picture_.h <= 0 || picture_.area.empty()) {
        picture_ = InkPicture{};
        return;
    }
    const int width = picture_.area.w;
    columns_.resize(size_t(width));
    for (int x = 0; x < width; ++x) columns_[size_t(x)] = uint16_t((2 * x + 1) * picture_.w / (2 * width));
    look();
}

void InkBlock::look() {
    if (picture_.px == nullptr) return;
    seen_.assign(size_t(picture_.h), Span{});
    const int width = picture_.area.w;
    for (int y = 0; y < picture_.h; ++y) {
        const uint8_t* const row = picture_.px + ptrdiff_t(y) * picture_.w;
        const auto nothing = [&](int x) { return picture_.inks[row[columns_[size_t(x)]]].share == 0; };
        int from = 0, to = width;
        while (from < to && nothing(from)) ++from;
        while (to > from && nothing(to - 1)) --to;
        seen_[size_t(y)] = Span{int16_t(from), int16_t(to)};
    }
}

void InkBlock::layOver(const PixelBlock& dst) const {
    if (picture_.px == nullptr) return;
    const Rect& area = picture_.area;
    const Rect c = intersection(dst.area, area);
    for (int y = c.y; y < c.bottom(); ++y) {
        const int from = (2 * (y - area.y) + 1) * picture_.h / (2 * area.h);
        const Span& seen = seen_[size_t(from)];
        const int x0 = std::max<int>(c.x - area.x, seen.from), x1 = std::min<int>(c.right() - area.x, seen.to);
        if (x1 <= x0) continue;
        const uint8_t* const row = picture_.px + ptrdiff_t(from) * picture_.w;
        const uint16_t* at = columns_.data() + x0;
        uint16_t* d = dst.at(area.x + x0, y);
        for (int n = x1 - x0; n > 0; --n, ++d) {
            const Ink& ink = picture_.inks[row[*at++]];
            if (ink.share == kWholeShare) *d = ink.color;
            else if (ink.share != 0) *d = panelColor(blendColor(panelColor(*d), panelColor(ink.color), ink.share));
        }
    }
}

DASH_IN_RAM void enlargePixels(const PixelBlock& dst, const EnlargedPicture& p) {
    const Rect c = intersection(dst.area, p.area());
    int drawn = -1;  // the picture's row in the dst row above this one
    for (int y = c.y; y < c.bottom(); ++y) {
        const int row = (y - p.y) / p.scale;
        uint16_t* const d = dst.at(c.x, y) - c.x;  // d[x]: the pixel at (x, y)
        if (row == drawn) {
            std::memcpy(d + c.x, d + c.x - dst.area.w, size_t(c.w) * 2);
            continue;
        }
        drawn = row;
        const uint8_t* const s = p.px + size_t(row) * p.w;
        const auto put = [&](int x) { d[x] = p.palette[s[(x - p.x) / p.scale]]; };
        int x = c.x;
        while (x < c.right() && (x - p.x) % p.scale != 0) put(x++);
        const int whole = (c.right() - x) / p.scale;
        repeatPixels(d + x, s + (x - p.x) / p.scale, whole, p.palette, p.scale);
        for (x += whole * p.scale; x < c.right(); ++x) put(x);
    }
}

void discPixels(const PixelBlock& dst, float cx, float cy, float r, uint16_t color) {
    const int top = std::max<int>(dst.area.y, int(std::floor(cy - r)));
    const int bottom = std::min<int>(dst.area.bottom(), int(std::ceil(cy + r)));
    for (int y = top; y < bottom; ++y) {
        const float dy = float(y) + 0.5f - cy;
        const float rest = r * r - dy * dy;
        if (rest < 0) continue;
        const float half = std::sqrt(rest);
        const int x0 = std::max<int>(dst.area.x, int(std::ceil(cx - half - 0.5f)));
        const int x1 = std::min<int>(dst.area.right(), int(std::floor(cx + half - 0.5f)) + 1);
        if (x1 > x0) std::fill(dst.at(x0, y), dst.at(x0, y) + (x1 - x0), color);
    }
}

Rect RingPiece::area() const {
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
    const auto add = [&](float dirX, float dirY, float r) {
        left = std::min(left, cx + dirX * r);
        right = std::max(right, cx + dirX * r);
        top = std::min(top, cy + dirY * r);
        bottom = std::max(bottom, cy + dirY * r);
    };
    for (const float r : {inner, outer}) {
        add(fromX, fromY, r);
        add(toX, toY, r);
    }
    // It reaches further where it passes straight above, beside or below the middle.
    constexpr float kStraight[][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
    for (const auto& d : kStraight) {
        if (clockwiseOf(fromX, fromY, d[0], d[1]) >= 0 && clockwiseOf(toX, toY, d[0], d[1]) <= 0) add(d[0], d[1], outer);
    }
    const int x = int(std::floor(left)), y = int(std::floor(top));
    return Rect{int16_t(x), int16_t(y), int16_t(int(std::ceil(right)) - x), int16_t(int(std::ceil(bottom)) - y)};
}

void ringPixels(const PixelBlock& dst, const RingPiece& p, uint16_t color) {
    const int top = std::max<int>(dst.area.y, int(std::floor(p.cy - p.outer)));
    const int bottom = std::min<int>(dst.area.bottom(), int(std::ceil(p.cy + p.outer)));
    for (int y = top; y < bottom; ++y) {
        const float dy = float(y) + 0.5f - p.cy;
        const float reach = p.outer * p.outer - dy * dy, hole = p.inner * p.inner - dy * dy;
        if (reach < 0) continue;
        int x0 = dst.area.x, x1 = dst.area.right();
        cutRow(x0, x1, p.cx, dy, p.fromX, p.fromY, true);
        cutRow(x0, x1, p.cx, dy, p.toX, p.toY, false);
        if (x1 <= x0) continue;
        // On both sides of the hole: the pixels with their middle in [from, to).
        const auto fill = [&](float from, float to) {
            const int a = std::max(x0, int(std::ceil(from - 0.5f))), b = std::min(x1, int(std::ceil(to - 0.5f)));
            if (b > a) std::fill(dst.at(a, y), dst.at(a, y) + (b - a), color);
        };
        const float outer = std::sqrt(reach), inner = hole > 0 ? std::sqrt(hole) : 0;
        fill(p.cx - outer, p.cx - inner);
        fill(p.cx + inner, p.cx + outer);
    }
}

void layMappedPixels(const PixelBlock& dst, const Rect& r, const uint16_t* picture, int w, int h,
                     const PixelMap& map, uint16_t seeThrough) {
    const Rect c = intersection(dst.area, r);
    // Whole numbers with 16 bits behind the point: an addition per pixel.
    constexpr float kOne = 65536.0f;
    const int32_t du = int32_t(std::lround(map.uRight * kOne)), dv = int32_t(std::lround(map.vRight * kOne));
    for (int y = c.y; y < c.bottom(); ++y) {
        int32_t u = int32_t(std::lround((map.u + map.uRight * c.x + map.uDown * y) * kOne));
        int32_t v = int32_t(std::lround((map.v + map.vRight * c.x + map.vDown * y) * kOne));
        uint16_t* d = dst.at(c.x, y);
        for (int x = 0; x < c.w; ++x, u += du, v += dv) {
            // A negative one becomes a large number: outside as well.
            const uint32_t px = uint32_t(u >> 16), py = uint32_t(v >> 16);
            if (px >= uint32_t(w) || py >= uint32_t(h)) continue;
            const uint16_t color = picture[py * uint32_t(w) + px];
            if (color != seeThrough) d[x] = color;
        }
    }
}

}  // namespace dash
