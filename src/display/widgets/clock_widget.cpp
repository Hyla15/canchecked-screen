#include "clock_widget.h"

#include <cstring>

void ClockWidget::setup(DisplayDriver* display, Rect area, const char* sample) {
    place(display, area);
    sample_ = sample;
    font_ = digitsFont(area_.h);
}

void ClockWidget::spriteReady() {
    lgfx::LGFX_Sprite& s = sprite_;
    s.setFont(font_);
    s.setTextSize(1.0f);
    const float tw = float(s.textWidth(sample_));
    const float fh = float(s.fontHeight());
    const float byWidth = tw > 0 ? float(area_.w) * 0.92f / tw : 1.0f;
    const float byHeight = fh > 0 ? float(area_.h) * 0.85f / fh : 1.0f;
    scale_ = byWidth < byHeight ? byWidth : byHeight;
    if (scale_ <= 0.05f) scale_ = 0.05f;
}

void ClockWidget::update(const char* text, uint16_t color) {
    if (!allocated_) return;
    if (drawnOnce_ && color == shownColor_ && std::strcmp(text, shown_) == 0) return;
    strlcpy(shown_, text, sizeof shown_);
    shownColor_ = color;

    lgfx::LGFX_Sprite& s = sprite_;
    clear(Rect{0, 0, area_.w, area_.h});
    drawnOnce_ = true;
    s.setFont(font_);
    s.setTextSize(scale_);
    s.setTextColor(color);
    s.setTextDatum(lgfx::textdatum_t::middle_center);
    s.drawString(text, area_.w / 2, area_.h / 2);
    drawn(Rect{0, 0, area_.w, area_.h});
}
