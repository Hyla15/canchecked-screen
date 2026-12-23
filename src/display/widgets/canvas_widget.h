#pragma once

#include <LovyanGFX.hpp>

#include "dashcore/compositor.h"
#include "display/display_driver.h"

// What every widget of a page has in common: its area of the screen, and a sprite of that size
// it draws in. It never draws on the screen itself: the sprite is a layer of the compositor,
// which lays it over the page's background and the widgets below it. A widget has an update()
// that draws what is different, and tells the compositor where (drawn()).
class CanvasWidget {
public:
    virtual ~CanvasWidget() = default;

    // The font for digits about `h` pixels high: the closest size, as scaling costs sharpness.
    static const lgfx::GFXfont* digitsFont(int16_t h) {
        return h >= 110 ? &fonts::DejaVu72 : (h >= 70 ? &fonts::DejaVu56 : &fonts::DejaVu40);
    }

    // Makes its sprite, as the next layer of `screen`. False without memory.
    virtual bool addTo(dash::Compositor& screen);
    bool active() const { return allocated_; }

    // What its sprite is filled with behind the text or the gauge from now on: the compositor's
    // see-through colour, or a colour of its own (an alert's).
    void setBackground(uint16_t color) {
        if (color != background_) drawnOnce_ = false;
        background_ = color;
    }

protected:
    // A new place on the screen (an empty area: none): no sprite yet.
    void place(DisplayDriver* display, const Rect& area);
    // Its pixels become a layer; for one that has more than a see-through colour (dash::Veil).
    virtual size_t addLayer(dash::Compositor& screen, const dash::PixelBlock& pixels) { return screen.addLayer(pixels); }
    // It has its sprite now: for what is measured with that (font sizes) or goes with it.
    virtual void spriteReady() {}
    // Fills `part` with the background, to draw there again. What is there has been drawn() before.
    void clear(const Rect& part) {
        if (drawnOnce_ && screen_->clearLayer(layer_, dash::offsetRect(part, area_.x, area_.y), background_)) return;
        sprite_.fillRect(part.x, part.y, part.w, part.h, background_);
    }
    // `part` of the widget was drawn again: call it after the drawing, as the compositor looks
    // what there is now.
    void drawn(const Rect& part) { screen_->changedLayer(layer_, dash::offsetRect(part, area_.x, area_.y)); }
    // Draws (or only measures) a unit in `s`, in its font and size, from `x` with its baseline at
    // `baseline`. A leading degree sign is a small ring, as the fonts do not have it. Returns its
    // width in pixels.
    static int16_t drawUnit(lgfx::LGFX_Sprite& s, const char* unit, int16_t x, int16_t baseline, uint16_t color, bool measureOnly);
    // Internal RAM is kept for Wi-Fi, the web server and the stacks: only a tiny one goes there. PSRAM is fast
    // enough for drawing digits.
    virtual bool spriteInPsram() const { return size_t(area_.w) * area_.h * 2 > 4 * 1024; }

    DisplayDriver* display_ = nullptr;
    lgfx::LGFX_Sprite sprite_;
    Rect area_;
    uint16_t background_ = 0;
    bool allocated_ = false;
    bool drawnOnce_ = false;  // false: the next update() draws all of it

    dash::Compositor* screen_ = nullptr;
    size_t layer_ = 0;  // of screen_
};
