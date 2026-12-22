#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "light_shape.h"
#include "pixels.h"
#include "viewport.h"

namespace dash {

// Takes the screen's pixels strip by strip (the panel driver; a picture in memory in the
// tests). Coordinates and pixels as in pixels.h.
class StripPanel {
public:
    virtual ~StripPanel() = default;
    // Room for the next strip, stripPixels() of them (at least eight rows of the panel).
    virtual uint16_t* strip() = 0;
    virtual size_t stripPixels() const = 0;
    // Shows what was put in strip() on `area` (x, y, w and h even). May still be busy with it
    // when it returns: strip() is another piece of memory then.
    virtual void sendStrip(const Rect& area) = 0;
};

// Something that can paint any part of the screen: the page's background.
class PixelSource {
public:
    virtual ~PixelSource() = default;
    virtual void paint(const PixelBlock& dst) const = 0;
};

// Puts the screen together and sends what changed. From the bottom up: the background, the
// layers (widgets) in the order they were added, and the lights (the shift lights) over
// everything.
//
// A layer keeps its own pixels; those of the see-through colour show what lies below it. It can have
// two more colours that stand for something: its veils, which go over what lies below for a share
// (the plate of a gauge, the empty part of its meter). How much, and in what colour, can change
// without drawing in the layer.
// Whoever draws in one says where (changedLayer()); flush() then puts those areas together
// again, with everything that lies there, and sends them. Nothing else writes to the panel
// while a page is shown, so what lies on top stays on top, whatever changes under or beside it.
//
// The strips are put together in the panel's transfer memory: one is on its way while the
// next is made. Every strip costs time of its own, so what lies close together shares one. The
// corners a round screen does not have are left out.
class Compositor {
public:
    // Starts a screen without layers and lights: `panel`'s size and shape in its own
    // orientation, the screen turned by `rotation`, over `background`. Everything is sent.
    // `seeThrough` (RGB565): close to the colour of the background, as what is drawn with soft
    // edges fades into it.
    void begin(StripPanel& out, const Viewport& panel, uint8_t rotation, const PixelSource& background,
               uint16_t seeThrough);

    // Adds a layer over the earlier ones, and returns its number. The pixels must stay where
    // they are; they show after changedLayer().
    size_t addLayer(const PixelBlock& layer);
    // One with veils (RGB565, as every colour here); an ink that is the see-through colour is none.
    size_t addLayer(const PixelBlock& layer, const Veil (&veils)[kVeils]);
    // A picture in inks as the next layer (its area on the panel), and another one in its place.
    size_t addPicture(const InkPicture& picture);
    void setPicture(size_t layer, const InkPicture& picture);
    // Shows veil `i` as `veil` from now on. With another ink the layer has to be drawn again.
    void setVeil(size_t layer, size_t i, const Veil& veil);
    // Adds a light, off.
    void addLight(const LightShape& shape, uint16_t color);
    void setLight(size_t index, bool on);
    // One colour instead of the background (the screen flashes), and the background again.
    void showColor(uint16_t color);
    void showBackground();

    // `area` of the screen must be sent again: the background changed there, or something was
    // drawn in that layer (call it after the drawing); changedAll(): all of it.
    void changed(const Rect& area);
    void changedLayer(size_t layer, const Rect& area);
    void changedAll();
    // Sends what changed since the last time.
    void flush();

private:
    struct Light {
        LightShape::Kind kind = LightShape::Kind::Disc;
        Rect area;       // on the panel, as the rest
        RingPiece ring;  // of an Arc
        uint16_t color = 0;
        bool on = false;

        void paint(const PixelBlock& strip) const;
    };

    // A block of pixels, or a picture in inks.
    struct Layer {
        SparseBlock pixels;
        InkBlock picture;
        bool inked = false;
    };

    Rect toPanel(const Rect& area) const { return rotateToPanel(area, rotation_, panel_.width(), panel_.height()); }
    Rect whole() const { return Rect{0, 0, panel_.width(), panel_.height()}; }
    void changedOnPanel(const Rect& area);
    void send(const Rect& strip);
    void paint(const PixelBlock& strip) const;

    StripPanel* out_ = nullptr;
    Viewport panel_;
    uint8_t rotation_ = 0;
    const PixelSource* background_ = nullptr;
    uint16_t seeThrough_ = 0;
    bool plain_ = false;  // color_ instead of the background
    uint16_t color_ = 0;
    std::vector<Layer> layers_;
    std::vector<Light> lights_;
    std::vector<Rect> changed_;  // on the panel
};

}  // namespace dash
