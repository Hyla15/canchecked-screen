#pragma once

#include <LovyanGFX.hpp>

#include "display/backdrop.h"
#include "display/display_driver.h"

// The clock of a custom page: one line of text ("14:05"), centred and as large as its
// area allows for the widest text it can show. Redraws only when the text or a colour
// changes. Like the other widgets it can share a canvas with widgets it overlaps:
// attach(), refresh(), draw().
class ClockWidget {
public:
    // An empty area: no clock. `sample` is the widest text, for the font size.
    void setup(DisplayDriver* display, Rect area, const char* sample);
    bool allocate();
    // Shared canvas, which covers `canvasArea` of the screen: the widget's area starts at
    // (ox, oy) in it.
    bool attach(lgfx::LGFX_Sprite* canvas, int16_t ox, int16_t oy, const Rect& canvasArea);
    void setBackground(const Fill& fill) {
        if (fill != background_) drawnOnce_ = false;
        background_ = fill;
    }
    // The sprite it draws into (own sprite only; nullptr otherwise) and its area.
    lgfx::LGFX_Sprite* ownSprite() { return allocated_ && !shared_ ? &sprite_ : nullptr; }
    const Rect& area() const { return area_; }
    bool active() const { return allocated_; }

    bool update(const char* text, uint16_t color, bool force = false);
    bool refresh(const char* text, uint16_t color, bool force = false);
    // `push`: an own sprite is also sent to the panel.
    void draw(const Fill& canvas, bool push = true);

private:
    void computeScale();

    DisplayDriver* display_ = nullptr;
    lgfx::LGFX_Sprite sprite_;
    lgfx::LGFX_Sprite* target_ = nullptr;
    int16_t ox_ = 0;
    int16_t oy_ = 0;
    bool shared_ = false;
    Rect area_;
    const lgfx::IFont* font_ = nullptr;
    const char* sample_ = "00:00";
    float scale_ = 1.0f;
    char shown_[16] = {};
    uint16_t shownColor_ = 0;
    Fill background_;
    Rect canvasArea_;
    // Where it draws on the screen: its area, or where (ox_, oy_) puts it in a shared canvas.
    Rect drawnArea() const { return Rect{int16_t(canvasArea_.x + ox_), int16_t(canvasArea_.y + oy_), area_.w, area_.h}; }
    bool allocated_ = false;
    bool drawnOnce_ = false;
};
