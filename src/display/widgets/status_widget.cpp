#include "status_widget.h"

#include <cstring>

void StatusWidget::setup(DisplayDriver* display, Rect area, const lgfx::IFont* font) {
    place(display, area);
    font_ = font;
}

void StatusWidget::spriteReady() {
    lgfx::LGFX_Sprite& s = sprite_;
    s.setFont(font_);
    s.setTextSize(1.0f);
    const float fh = float(s.fontHeight());
    scale_ = fh > 0 ? float(area_.h) * 0.75f / fh : 1.0f;
}

void StatusWidget::update(const char* text, uint16_t dotColor, uint16_t textColor) {
    if (!allocated_) return;
    if (drawnOnce_ && dotColor == shownDot_ && textColor == shownText_ && std::strcmp(text, shown_) == 0) {
        return;
    }
    strlcpy(shown_, text, sizeof shown_);
    shownDot_ = dotColor;
    shownText_ = textColor;

    lgfx::LGFX_Sprite& s = sprite_;
    clear(Rect{0, 0, area_.w, area_.h});
    drawnOnce_ = true;
    s.setFont(font_);
    s.setTextSize(scale_);
    const int16_t textW = int16_t(s.textWidth(text));
    const int16_t r = int16_t(area_.h * 0.18f) < 3 ? 3 : int16_t(area_.h * 0.18f);
    const int16_t gap = int16_t(r * 2);
    const int16_t x0 = int16_t((area_.w - (2 * r + gap + textW)) / 2);
    const int16_t cy = int16_t(area_.h / 2);

    s.fillCircle(x0 + r, cy, r, dotColor);
    s.setTextColor(textColor);
    s.setTextDatum(lgfx::textdatum_t::middle_left);
    s.drawString(text, x0 + 2 * r + gap, cy);
    drawn(Rect{0, 0, area_.w, area_.h});
}
