#include "status_widget.h"

#include <cstring>

void StatusWidget::setup(DisplayDriver* display, Rect area, const lgfx::IFont* font) {
    display_ = display;
    area_ = alignEvenInward(area);
    font_ = font;
    drawnOnce_ = false;
}

bool StatusWidget::allocate() {
    if (display_ == nullptr || area_.empty()) return false;
    allocated_ = display_->createSprite(sprite_, area_.w, area_.h, false);
    if (allocated_) {
        sprite_.setFont(font_);
        sprite_.setTextSize(1.0f);
        const float fh = float(sprite_.fontHeight());
        scale_ = fh > 0 ? float(area_.h) * 0.75f / fh : 1.0f;
    }
    return allocated_;
}

bool StatusWidget::update(const char* text, uint16_t dotColor, uint16_t textColor, bool force) {
    if (!allocated_) return false;
    if (!force && drawnOnce_ && dotColor == shownDot_ && textColor == shownText_ &&
        std::strcmp(text, shown_) == 0) {
        return false;
    }

    sprite_.fillSprite(background_);
    sprite_.setFont(font_);
    sprite_.setTextSize(scale_);
    const int16_t textW = int16_t(sprite_.textWidth(text));
    const int16_t r = int16_t(area_.h * 0.18f) < 3 ? 3 : int16_t(area_.h * 0.18f);
    const int16_t gap = int16_t(r * 2);
    const int16_t total = int16_t(2 * r + gap + textW);
    const int16_t x0 = int16_t((area_.w - total) / 2);
    const int16_t cy = int16_t(area_.h / 2);

    sprite_.fillCircle(x0 + r, cy, r, dotColor);
    sprite_.setTextColor(textColor);
    sprite_.setTextDatum(lgfx::textdatum_t::middle_left);
    sprite_.drawString(text, x0 + 2 * r + gap, cy);
    display_->push(sprite_, area_);

    strlcpy(shown_, text, sizeof shown_);
    shownDot_ = dotColor;
    shownText_ = textColor;
    drawnOnce_ = true;
    return true;
}
