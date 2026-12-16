#include "pixels.h"

#include <algorithm>
#include <cmath>
#include <cstring>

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

void repeatPixels(uint16_t* d, const uint8_t* s, int count, const uint16_t* palette, int times) {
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
void layRow(uint16_t* d, const uint16_t* s, int count, uint16_t seeThrough) {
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

// Whether any of `count` pixels has another colour than `color`.
bool hasOther(const uint16_t* s, int count, uint16_t color) {
    for (; count > 0; --count) {
        if (*s++ != color) return true;
    }
    return false;
}

}  // namespace

void fillPixels(const PixelBlock& dst, uint16_t color) {
    const size_t count = size_t(dst.area.w) * dst.area.h;
    if ((color >> 8) == (color & 0xFF)) {  // black, mostly: three times as fast
        std::memset(dst.px, color & 0xFF, count * 2);
    } else {
        std::fill_n(dst.px, count, color);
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
    : block_(block), seeThrough_(seeThrough), cell_(16 * ((block.area.w + 511) / 512)), filled_(size_t(block.area.h), 0) {}

void SparseBlock::look(const Rect& area) {
    const Rect c = intersection(area, block_.area);
    if (c.empty()) return;
    const int first = (c.x - block_.area.x) / cell_, last = (c.right() - 1 - block_.area.x) / cell_;
    for (int y = c.y; y < c.bottom(); ++y) {
        uint32_t& row = filled_[size_t(y - block_.area.y)];
        for (int i = first; i <= last; ++i) {
            const int x = block_.area.x + i * cell_;
            const bool filled = hasOther(block_.at(x, y), std::min(cell_, block_.area.right() - x), seeThrough_);
            row = (row & ~(1u << i)) | uint32_t(filled) << i;
        }
    }
}

void SparseBlock::layOver(const PixelBlock& dst) const {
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

void enlargePixels(const PixelBlock& dst, const EnlargedPicture& p) {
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
