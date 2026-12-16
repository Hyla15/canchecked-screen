#pragma once

#include "canvas_widget.h"

// A strip over the lower part of the screen with two lines of text, such as the address of the
// web page after joining a network (dash::JoinNotice). Nothing shows of it while there is
// nothing to say. Last in the drawing order, so it lies over the values.
class NoticeWidget : public CanvasWidget {
public:
    void setup(DisplayDriver* display);

    // A call with the same content draws nothing.
    void show(const char* top, const char* bottom, uint16_t accent);
    void hide();

private:
    bool spriteInPsram() const override { return true; }
    void line(const char* text, int16_t y, int16_t h, uint16_t color);

    bool shown_ = false;
    String top_, bottom_;
    uint16_t accent_ = 0;
};
