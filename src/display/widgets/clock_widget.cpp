#include "clock_widget.h"

#include <cstring>

void ClockWidget::setup(DisplayDriver* display, Rect area, const char* sample) {
    place(display, area);
    sample_ = sample;
    // The source font closest to the final size: less scaling, crisper digits.
    font_ = area_.h >= 110 ? &fonts::DejaVu72 : (area_.h >= 70 ? &fonts::DejaVu56 : &fonts::DejaVu40);
}

void ClockWidget::targetChanged() {
    lgfx::LGFX_Sprite& s = *target_;
    s.setFont(font_);
    s.setTextSize(1.0f);
    const float tw = float(s.textWidth(sample_));
    const float fh = float(s.fontHeight());
    const float byWidth = tw > 0 ? float(area_.w) * 0.92f / tw : 1.0f;
    const float byHeight = fh > 0 ? float(area_.h) * 0.85f / fh : 1.0f;
    scale_ = byWidth < byHeight ? byWidth : byHeight;
    if (scale_ <= 0.05f) scale_ = 0.05f;
}

bool ClockWidget::refresh(const char* text, uint16_t color, bool force) {
    if (!allocated_) return false;
    if (!force && drawnOnce_ && color == shownColor_ && std::strcmp(text, shown_) == 0) return false;
    strlcpy(shown_, text, sizeof shown_);
    shownColor_ = color;
    drawnOnce_ = true;
    return true;
}

void ClockWidget::draw(const Fill& canvas, bool push) {
    if (!allocated_ || target_ == nullptr) return;
    lgfx::LGFX_Sprite& s = *target_;
    paintBackground(s, canvas);
    s.setFont(font_);
    s.setTextSize(scale_);
    s.setTextColor(shownColor_);
    s.setTextDatum(lgfx::textdatum_t::middle_center);
    s.drawString(shown_, ox_ + area_.w / 2, oy_ + area_.h / 2);
    pushOwn(push);
}

bool ClockWidget::update(const char* text, uint16_t color, bool force) {
    if (!refresh(text, color, force)) return false;
    draw(background_);
    return true;
}
