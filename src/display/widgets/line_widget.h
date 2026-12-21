#pragma once

#include "canvas_widget.h"

// A dividing line of a custom page: a bar in one colour, drawn once.
class LineWidget : public CanvasWidget {
public:
    void setup(DisplayDriver* display, const Rect& area, uint16_t color) {
        place(display, area);
        color_ = color;
    }

private:
    void spriteReady() override {
        sprite_.fillScreen(color_);
        drawn(Rect{0, 0, area_.w, area_.h});
    }
    // Drawn once, so internal RAM would gain nothing.
    bool spriteInPsram() const override { return true; }

    uint16_t color_ = 0;
};
