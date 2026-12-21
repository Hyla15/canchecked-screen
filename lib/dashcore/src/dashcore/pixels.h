#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "viewport.h"

// Blocks of pixels as the panel takes them: in the panel's own orientation (see
// rotateToPanel()) and byte order. The screen is put together from these (compositor.h). A
// LovyanGFX sprite made by DisplayDriver::createSprite holds its pixels the same way.
//
// All coordinates here are the panel's.

namespace dash {

// An RGB565 colour in the panel's byte order (the high byte first), and back.
constexpr uint16_t panelColor(uint16_t rgb565) { return uint16_t((rgb565 << 8) | (rgb565 >> 8)); }

// The pixels of `area`, row after row.
struct PixelBlock {
    uint16_t* px = nullptr;
    Rect area;

    uint16_t* at(int x, int y) const { return px + ptrdiff_t(y - area.y) * area.w + (x - area.x); }
};

// All of `dst` in one colour (panel byte order, as every colour below).
void fillPixels(const PixelBlock& dst, uint16_t color);

// Copies `r` from `src` to `dst`, as far as it lies in both.
void copyPixels(const PixelBlock& dst, const PixelBlock& src, const Rect& r);

// Lays `src` over `dst`, where they overlap: its pixels of the colour `seeThrough` are left out.
void layPixels(const PixelBlock& dst, const PixelBlock& src, uint16_t seeThrough);

// A block of pixels that is mostly see-through, such as a widget with a number in it. Reading
// it takes longest of all when the screen is put together (it is in PSRAM), so this notes where
// there is something to see and skips the rest.
class SparseBlock {
public:
    // Nothing of it is seen until look().
    SparseBlock(const PixelBlock& block, uint16_t seeThrough);
    // Looks what there is in `area`, after something was drawn there.
    void look(const Rect& area);
    // Lays it over `dst`, as layPixels() does.
    void layOver(const PixelBlock& dst) const;

private:
    PixelBlock block_;
    uint16_t seeThrough_;
    int cell_;                      // how many pixels of a row a bit of filled_ stands for
    std::vector<uint32_t> filled_;  // per row
};

// A picture of w x h pixels, each the number of a colour in `palette`, shown `scale` times
// enlarged with its corner on (x, y).
struct EnlargedPicture {
    const uint8_t* px = nullptr;
    const uint16_t* palette = nullptr;
    int16_t w = 0, h = 0;
    int16_t x = 0, y = 0;
    int16_t scale = 1;

    Rect area() const { return Rect{x, y, int16_t(w * scale), int16_t(h * scale)}; }
};
void enlargePixels(const PixelBlock& dst, const EnlargedPicture& picture);

// A filled circle: every pixel with its middle within `r` of (cx, cy).
void discPixels(const PixelBlock& dst, float cx, float cy, float r, uint16_t color);

// A piece of a ring: what lies between `inner` and `outer` from (cx, cy), a place between the
// pixels, clockwise from the direction (fromX, fromY) up to (toX, toY), less than half a turn.
// Pieces that meet in the same direction leave no gap between them, and share no pixel.
struct RingPiece {
    float cx = 0, cy = 0, inner = 0, outer = 0;
    float fromX = 0, fromY = 0, toX = 0, toY = 0;

    Rect area() const;  // the smallest rectangle around it
};
// Every pixel with its middle in it.
void ringPixels(const PixelBlock& dst, const RingPiece& piece, uint16_t color);

// Where the middle of a pixel of the panel lies in a picture that is turned, enlarged or
// mirrored: (u, v) for pixel (0, 0), and the step for a pixel to the right and for one down.
struct PixelMap {
    float u = 0, v = 0;
    float uRight = 0, vRight = 0;
    float uDown = 0, vDown = 0;
};
// Lays a picture of w x h pixels over `r` of `dst` through `map`, without its pixels of the
// colour `seeThrough`.
void layMappedPixels(const PixelBlock& dst, const Rect& r, const uint16_t* picture, int w, int h,
                     const PixelMap& map, uint16_t seeThrough);

}  // namespace dash
