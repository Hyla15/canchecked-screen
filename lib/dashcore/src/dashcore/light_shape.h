#pragma once

#include <cstdint>

#include "viewport.h"

namespace dash {

// What a light on the screen looks like (a shift light: shift_light.h places them, the
// compositor draws them over everything else). In logical screen pixels.
struct LightShape {
    enum class Kind : uint8_t {
        Disc,  // a filled circle in `box`, a square with an odd side
        Box,   // all of `box`
        Arc,   // a piece of a ring
    };
    Kind kind = Kind::Disc;
    Rect box;
    // Arc: what lies between `inner` and `outer` from (cx, cy), a place between the pixels, from
    // the angle `from` clockwise to `to`: degrees, 0 at the top, less than half a turn apart.
    float cx = 0, cy = 0, inner = 0, outer = 0;
    float from = 0, to = 0;

    // The circle of radius `r` around the pixel (x, y).
    static LightShape disc(int16_t x, int16_t y, int16_t r) {
        const int16_t size = int16_t(2 * r + 1);
        return filled(Kind::Disc, Rect{int16_t(x - r), int16_t(y - r), size, size});
    }
    static LightShape filledBox(const Rect& box) { return filled(Kind::Box, box); }

private:
    static LightShape filled(Kind kind, const Rect& box) {
        LightShape s;
        s.kind = kind;
        s.box = box;
        return s;
    }
};

}  // namespace dash
