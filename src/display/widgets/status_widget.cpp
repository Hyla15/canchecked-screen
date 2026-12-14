#include "status_widget.h"

#include <cstring>

void StatusWidget::setup(DisplayDriver* display, Rect area, const lgfx::IFont* font) {
    display_ = display;
    area_ = alignEvenInward(area);
    font_ = font;
    drawnOnce_ = false;
    allocated_ = false;
    shared_ = false;
    target_ = nullptr;
    if (area_.empty()) sprite_.deleteSprite();
}

void StatusWidget::computeScale() {
    lgfx::LGFX_Sprite& s = *target_;
    s.setFont(font_);
    s.setTextSize(1.0f);
    const float fh = float(s.fontHeight());
    scale_ = fh > 0 ? float(area_.h) * 0.75f / fh : 1.0f;
}

bool StatusWidget::allocate() {
    if (display_ == nullptr || area_.empty()) return false;
    allocated_ = display_->createSprite(sprite_, area_.w, area_.h, false);
    shared_ = false;
    target_ = &sprite_;
    canvasArea_ = area_;
    ox_ = 0;
    oy_ = 0;
    if (allocated_) computeScale();
    return allocated_;
}

bool StatusWidget::attach(lgfx::LGFX_Sprite* canvas, int16_t ox, int16_t oy, const Rect& canvasArea) {
    if (canvas == nullptr || area_.empty()) return false;
    canvasArea_ = canvasArea;
    sprite_.deleteSprite();
    shared_ = true;
    target_ = canvas;
    ox_ = ox;
    oy_ = oy;
    allocated_ = true;
    computeScale();
    return true;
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
    if (!shared_ || background_ != canvas) background_.paint(s, canvasArea_, drawnArea());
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
    if (!shared_ && push) display_->push(sprite_, area_);
}

bool StatusWidget::update(const char* text, uint16_t dotColor, uint16_t textColor, bool force) {
    if (!refresh(text, dotColor, textColor, force)) return false;
    draw(background_);
    return true;
}
