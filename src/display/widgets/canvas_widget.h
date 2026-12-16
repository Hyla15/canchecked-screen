#pragma once

#include <LovyanGFX.hpp>

#include "display/backdrop.h"
#include "display/display_driver.h"

// What every widget of a page has in common: its area of the screen, and where it draws it.
// Alone on its area it has a sprite of its own (allocate()) and pushes that itself. Widgets
// that overlap (custom pages, a shift-light dot over a value) share one canvas instead
// (attach()): the layout engine asks each whether it changed, draws all of them into the
// canvas in their order and pushes that; their backgrounds are then see-through.
//
// What lies behind a widget is a Fill: a colour, or the page's backdrop (picture, animal).
class CanvasWidget {
public:
    virtual ~CanvasWidget() = default;

    // The font for digits about `h` pixels high: the closest size, as scaling costs sharpness.
    static const lgfx::IFont* digitsFont(int16_t h) {
        return h >= 110 ? &fonts::DejaVu72 : (h >= 70 ? &fonts::DejaVu56 : &fonts::DejaVu40);
    }

    // Own sprite (alone on its area). False without memory.
    bool allocate();
    // Shared canvas, which covers `canvasArea` of the screen: the widget's area starts at
    // (ox, oy) in it. No own sprite.
    bool attach(lgfx::LGFX_Sprite* canvas, int16_t ox, int16_t oy, const Rect& canvasArea);
    // What lies behind it from now on (drawn again at the next update).
    void setBackground(const Fill& fill) {
        if (fill != background_) drawnOnce_ = false;
        background_ = fill;
    }

    // Draws what it took last into its sprite or the shared canvas, `canvas` being what the
    // canvas is filled with (its background is painted only where it differs). An own sprite
    // is also pushed, unless `push` is false.
    virtual void draw(const Fill& canvas, bool push = true) = 0;
    // Own sprite: the background under `part` (screen coordinates) changed. Draws that part
    // again into the sprite, without pushing it (the layout engine sends it with the band).
    virtual void redrawBackground(const Rect& part) { draw(background_, false); }

    // The sprite it draws into (own sprite only; nullptr otherwise) and its area.
    lgfx::LGFX_Sprite* ownSprite() { return allocated_ && !shared_ ? &sprite_ : nullptr; }
    const Rect& area() const { return area_; }
    bool active() const { return allocated_; }

protected:
    // A new place on the screen (an empty area: none): no sprite or canvas yet.
    void place(DisplayDriver* display, const Rect& area);
    // After allocate() or attach(): for what depends on the target (font sizes, caches).
    virtual void targetChanged() {}
    // Where allocate() puts the own sprite. A line of text (clock, status) stays in internal
    // RAM, which is faster to draw into and to send.
    virtual bool spriteInPsram() const { return false; }

    // Where it draws on the screen: its area, or where (ox_, oy_) puts it in a shared canvas.
    Rect drawnArea() const { return Rect{int16_t(canvasArea_.x + ox_), int16_t(canvasArea_.y + oy_), area_.w, area_.h}; }
    // Its background into `s`, unless a shared canvas has that already.
    void paintBackground(lgfx::LGFX_Sprite& s, const Fill& canvas) const {
        if (!shared_ || background_ != canvas) background_.paint(s, canvasArea_, drawnArea());
    }
    // An own sprite to the panel.
    void pushOwn(bool push) {
        if (!shared_ && push) display_->push(sprite_, area_);
    }

    DisplayDriver* display_ = nullptr;
    lgfx::LGFX_Sprite sprite_;
    lgfx::LGFX_Sprite* target_ = nullptr;  // &sprite_, or a shared canvas
    int16_t ox_ = 0;                        // area_ in target_
    int16_t oy_ = 0;
    bool shared_ = false;
    Rect area_;
    Rect canvasArea_;                       // what target_ covers on the screen
    Fill background_;                       // what lies behind it
    bool allocated_ = false;
    bool drawnOnce_ = false;
};
