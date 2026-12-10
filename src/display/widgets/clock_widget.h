#pragma once

#include <LovyanGFX.hpp>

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
    bool attach(lgfx::LGFX_Sprite* canvas, int16_t ox, int16_t oy);
    void setBackground(uint16_t rgb565) { background_ = rgb565; drawnOnce_ = false; }
    bool active() const { return allocated_; }

    bool update(const char* text, uint16_t color, bool force = false);
    bool refresh(const char* text, uint16_t color, bool force = false);
    void draw(uint16_t canvasBackground);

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
    uint16_t background_ = 0x0000;
    bool allocated_ = false;
    bool drawnOnce_ = false;
};
