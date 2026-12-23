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

// `over` on `under` (RGB565) for a share of 0..kWholeShare.
constexpr uint32_t kWholeShare = 32;
constexpr uint16_t blendColor(uint16_t under, uint16_t over, uint32_t share) {
    constexpr uint32_t kParts = 0x07E0F81F;  // green in the upper half, so nothing runs over
    const uint32_t u = (under | uint32_t(under) << 16) & kParts, o = (over | uint32_t(over) << 16) & kParts;
    const uint32_t r = ((u * (kWholeShare - share) + o * share + 0x02008010) >> 5) & kParts;
    return uint16_t(r | r >> 16);
}

// The pixels of `area`, row after row.
struct PixelBlock {
    uint16_t* px = nullptr;
    Rect area;

    uint16_t* at(int x, int y) const { return px + ptrdiff_t(y - area.y) * area.w + (x - area.x); }
};

// All of `dst` in one colour (panel byte order, as every colour below).
void fillPixels(const PixelBlock& dst, uint16_t color);
// And `count` pixels in a row.
void fillRow(uint16_t* d, int count, uint16_t color);

// Copies `r` from `src` to `dst`, as far as it lies in both.
void copyPixels(const PixelBlock& dst, const PixelBlock& src, const Rect& r);

// Lays `src` over `dst`, where they overlap: its pixels of the colour `seeThrough` are left out.
void layPixels(const PixelBlock& dst, const PixelBlock& src, uint16_t seeThrough);

// A colour of a block of pixels that stands for another one, of which a share goes over what lies
// below: 0 is see-through, kWholeShare hides it.
struct Veil {
    uint16_t ink = 0;  // the pixels with this colour
    uint16_t color = 0;
    uint8_t share = 0;

    bool operator==(const Veil& o) const { return ink == o.ink && color == o.color && share == o.share; }
};
constexpr size_t kVeils = 2;  // of a block

// A block of pixels that is mostly see-through, such as a widget with a number in it. Reading
// it takes longest of all when the screen is put together (it is in PSRAM), so this notes where
// there is something to see and skips the rest. It also notes where there is nothing but its first
// veil (the plate of a gauge), which takes no reading either.
class SparseBlock {
public:
    // Nothing of it is seen until look(). It has no veils.
    SparseBlock(const PixelBlock& block, uint16_t seeThrough);
    const Rect& area() const { return block_.area; }
    const Veil& veil(size_t i) const { return veils_[i]; }
    uint16_t seeThrough() const { return seeThrough_; }
    // An ink that is the see-through colour is no veil. With another ink nothing is known of the
    // pixels until look().
    void setVeil(size_t i, const Veil& veil);
    // Looks what there is in `area`, after something was drawn there.
    void look(const Rect& area);
    // Makes all of `area` see-through: writes only where there was something.
    void clear(const Rect& area);
    // Puts pixels in the block, from x0 to x1 of row y (row[x] is the pixel at (x, y)), and looks what there is
    // without reading it back. Where there was nothing, or only the first veil, and still is, nothing is
    // written, unless it is `fresh`: what is in the block was never put there. Two tasks may do this for
    // different rows.
    void putRow(int y, int x0, int x1, const uint16_t* row, bool fresh);
    // Lays it over `dst`, as layPixels() does.
    void layOver(const PixelBlock& dst) const;

private:
    void layVeiled(const PixelBlock& dst) const;
    bool lookAtCell(int y, int i, const uint16_t* px);
    int cellAt(int x) const { return (x - block_.area.x) / cell_; }

    PixelBlock block_;
    uint16_t seeThrough_;
    int cell_;                      // how many pixels of a row a bit of filled_ stands for
    std::vector<uint32_t> filled_;  // per row
    std::vector<uint32_t> plain_;   // with veils: where there is only the first one
    Veil veils_[kVeils];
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

// A colour of which a share (0..kWholeShare) goes over what lies below.
struct Ink {
    uint16_t color = 0;
    uint8_t share = 0;
};

// A picture of w x h pixels, each the number of an ink, stretched over `area`.
struct InkPicture {
    const uint8_t* px = nullptr;  // nullptr: nothing to see
    const Ink* inks = nullptr;
    int16_t w = 0, h = 0;
    Rect area;
};

// Lays such a picture over other pixels. It notes for each of its rows where there is something to see,
// and reads no more than that.
class InkBlock {
public:
    InkBlock() = default;
    explicit InkBlock(const InkPicture& picture);
    const Rect& area() const { return picture_.area; }
    // The pixels or the inks are different now.
    void look();
    void layOver(const PixelBlock& dst) const;

private:
    struct Span {
        int16_t from = 0, to = 0;  // pixels of a row of the area
    };
    InkPicture picture_;
    std::vector<uint16_t> columns_;  // which pixel of the picture each pixel of a row shows
    std::vector<Span> seen_;         // per row of the picture
};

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
