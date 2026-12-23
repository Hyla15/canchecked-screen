#pragma once

#include "canvas_widget.h"
#include "dashcore/layout.h"

// A small red dot below the values while a log is recorded; an open one while it waits for the ECU. On every page.
class RecordSign : public CanvasWidget {
public:
    enum class Shows : uint8_t { Nothing, Waiting, Recording };
    static constexpr uint32_t kColor = 0xFF1A1A;

    void setup(DisplayDriver* display) {
        place(display, dash::recordSignRect(display->viewport()));
        now_ = Shows::Nothing;
    }
    void show(Shows s) {
        if (!allocated_ || s == now_) return;
        now_ = s;
        const int16_t r = int16_t(area_.w / 2);
        sprite_.fillScreen(background_);
        if (s != Shows::Nothing) {
            sprite_.fillCircle(r, r, r - 1, 0x0000);  // so that it stands out on any page
            sprite_.fillCircle(r, r, r - 3, dash::toRgb565(kColor));
            if (s == Shows::Waiting) sprite_.fillCircle(r, r, r - 6, 0x0000);
        }
        drawn(Rect{0, 0, area_.w, area_.h});
    }

private:
    Shows now_ = Shows::Nothing;
};
