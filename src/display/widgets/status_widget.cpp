#include "status_widget.h"

#include <cstring>

void StatusWidget::setup(DisplayDriver* display, Rect area, const lgfx::IFont* font) {
    place(display, area);
    font_ = font;
}

void StatusWidget::targetChanged() {
    lgfx::LGFX_Sprite& s = *target_;
    s.setFont(font_);
    s.setTextSize(1.0f);
    const float fh = float(s.fontHeight());
    scale_ = fh > 0 ? float(area_.h) * 0.75f / fh : 1.0f;
}

bool StatusWidget::refresh(const char* text, uint16_t dotColor, uint16_t textColor, bool force) {
    if (!allocated_) return false;
    if (!force && drawnOnce_ && dotColor == shownDot_ && textColor == shownText_ &&
        std::strcmp(text, shown_) == 0) {
        return false;
    }
    strlcpy(shown_, text, sizeof shown_);
    shownDot_ = dotColor;
    shownText_ = textColor;
    drawnOnce_ = true;
    return true;
}

void StatusWidget::draw(const Fill& canvas, bool push) {
    if (!allocated_ || target_ == nullptr) return;
    lgfx::LGFX_Sprite& s = *target_;
    paintBackground(s, canvas);
    s.setFont(font_);
    s.setTextSize(scale_);
    const int16_t textW = int16_t(s.textWidth(shown_));
    const int16_t r = int16_t(area_.h * 0.18f) < 3 ? 3 : int16_t(area_.h * 0.18f);
    const int16_t gap = int16_t(r * 2);
    const int16_t total = int16_t(2 * r + gap + textW);
    const int16_t x0 = int16_t(ox_ + (area_.w - total) / 2);
    const int16_t cy = int16_t(oy_ + area_.h / 2);

    s.fillCircle(x0 + r, cy, r, shownDot_);
    s.setTextColor(shownText_);
    s.setTextDatum(lgfx::textdatum_t::middle_left);
    s.drawString(shown_, x0 + 2 * r + gap, cy);
    pushOwn(push);
}

bool StatusWidget::update(const char* text, uint16_t dotColor, uint16_t textColor, bool force) {
    if (!refresh(text, dotColor, textColor, force)) return false;
    draw(background_);
    return true;
}
