#pragma once

#include "canvas_widget.h"

// The clock of a custom page: one line of text ("14:05"), centred and as large as its
// area allows for the widest text it can show. Redraws only when the text or a colour
// changes.
class ClockWidget : public CanvasWidget {
public:
    // An empty area: no clock. `sample` is the widest text, for the font size.
    void setup(DisplayDriver* display, Rect area, const char* sample);

    // Takes the text and colour; true when it must be drawn again (draws nothing).
    bool refresh(const char* text, uint16_t color, bool force = false);
    // refresh(), and draws and pushes its own sprite when it changed.
    bool update(const char* text, uint16_t color, bool force = false);
    void draw(const Fill& canvas, bool push = true) override;

private:
    void targetChanged() override;

    const lgfx::IFont* font_ = nullptr;
    const char* sample_ = "00:00";
    float scale_ = 1.0f;
    char shown_[16] = {};
    uint16_t shownColor_ = 0;
};
