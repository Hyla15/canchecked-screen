#pragma once

#include <LovyanGFX.hpp>

#include "display/display_driver.h"

// One line of status text with a coloured dot in front, e.g. "● CAN 500k".
// Redraws only when text or colour changes. Like ValueWidget, it can share a canvas with
// widgets it overlaps (custom pages): attach(), refresh(), draw().
class StatusWidget {
public:
    // An empty area: no status line (update() then does nothing).
    void setup(DisplayDriver* display, Rect area, const lgfx::IFont* font);
    bool allocate();
    bool attach(lgfx::LGFX_Sprite* canvas, int16_t ox, int16_t oy);
    void setBackground(uint16_t rgb565) { background_ = rgb565; drawnOnce_ = false; }
    bool update(const char* text, uint16_t dotColor, uint16_t textColor, bool force = false);

    bool refresh(const char* text, uint16_t dotColor, uint16_t textColor, bool force = false);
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
    float scale_ = 1.0f;
    char shown_[32] = {};
    uint16_t shownDot_ = 0;
    uint16_t shownText_ = 0;
    uint16_t background_ = 0x0000;
    bool allocated_ = false;
    bool drawnOnce_ = false;
};
