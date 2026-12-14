#pragma once

#include "canvas_widget.h"

// One line of status text with a coloured dot in front, e.g. "● CAN 500k". Redraws only
// when the text or a colour changes.
class StatusWidget : public CanvasWidget {
public:
    // An empty area: no status line (update() then does nothing).
    void setup(DisplayDriver* display, Rect area, const lgfx::IFont* font);

    // Takes the text and colours; true when it must be drawn again (draws nothing).
    bool refresh(const char* text, uint16_t dotColor, uint16_t textColor, bool force = false);
    // refresh(), and draws and pushes its own sprite when it changed.
    bool update(const char* text, uint16_t dotColor, uint16_t textColor, bool force = false);
    void draw(const Fill& canvas, bool push = true) override;

private:
    void targetChanged() override;

    const lgfx::IFont* font_ = nullptr;
    float scale_ = 1.0f;
    char shown_[32] = {};
    uint16_t shownDot_ = 0;
    uint16_t shownText_ = 0;
};
