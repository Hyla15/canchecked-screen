#include "notice_widget.h"

namespace {

constexpr uint16_t kFill = 0x10A2;  // dark, and opaque over whatever is below
constexpr uint16_t kText = 0xFFFF;
constexpr uint16_t kSmall = 0xBDF7;
constexpr int16_t kEdge = 4;  // the coloured line along the top

}  // namespace

// The upper line has the widest text (an address), so the strip starts where a round screen
// still has room for that.
void NoticeWidget::setup(DisplayDriver* display) {
    const Viewport& vp = display->viewport();
    const int16_t h = int16_t(vp.height() * 0.19f);
    const int16_t y = vp.round() ? int16_t(vp.height() * 0.72f) : int16_t(vp.height() - h);
    place(display, Rect{0, y, vp.width(), h});
    shown_ = false;
}

// `text` in the middle of a band of the strip, as large as its width on this screen allows.
void NoticeWidget::line(const char* text, int16_t y, int16_t h, uint16_t color) {
    lgfx::LGFX_Sprite& s = sprite_;
    const int16_t room = display_->viewport().bandPx(int16_t(area_.y + y), h, 10).w;
    s.setFont(&fonts::DejaVu24);
    s.setTextSize(1.0f);
    const float width = float(s.textWidth(text));
    const float fits = width > 0 ? float(room) / width : 1.0f;
    s.setTextSize(fits < 1.0f ? fits : 1.0f);
    s.setTextColor(color);
    s.setTextDatum(lgfx::textdatum_t::middle_center);
    s.drawString(text, area_.w / 2, y + h / 2);
}

void NoticeWidget::show(const char* top, const char* bottom, uint16_t accent) {
    if (!allocated_) return;
    if (drawnOnce_ && shown_ && accent == accent_ && top_ == top && bottom_ == bottom) return;
    drawnOnce_ = shown_ = true;
    top_ = top;
    bottom_ = bottom;
    accent_ = accent;
    sprite_.fillScreen(kFill);
    sprite_.fillRect(0, 0, area_.w, kEdge, accent);
    const int16_t half = int16_t((area_.h - kEdge) / 2);
    line(top, kEdge, half, kText);
    line(bottom, int16_t(kEdge + half), half, kSmall);
    drawn(Rect{0, 0, area_.w, area_.h});
}

void NoticeWidget::hide() {
    if (!allocated_ || (drawnOnce_ && !shown_)) return;
    drawnOnce_ = true;
    shown_ = false;
    sprite_.fillScreen(background_);  // see-through
    drawn(Rect{0, 0, area_.w, area_.h});
}
