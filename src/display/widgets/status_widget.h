#pragma once

#include <LovyanGFX.hpp>

#include "display/display_driver.h"

// One line of status text with a coloured dot in front, e.g. "● CAN 500k".
// Redraws only when text or colour changes.
class StatusWidget {
public:
    void setup(DisplayDriver* display, Rect area, const lgfx::IFont* font);
    bool allocate();
    void setBackground(uint16_t rgb565) { background_ = rgb565; drawnOnce_ = false; }
    bool update(const char* text, uint16_t dotColor, uint16_t textColor, bool force = false);

private:
    DisplayDriver* display_ = nullptr;
    lgfx::LGFX_Sprite sprite_;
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
