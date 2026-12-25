#include "alert_strip_widget.h"

#include <algorithm>

#include "dashcore/layout.h"

void AlertStripWidget::setup(DisplayDriver* display) {
    place(display, dash::alertStripRect(display->viewport()));
    shown_ = false;
}

// How wide everything is in the sprite's font and size, with `value` as the number.
AlertStripWidget::Widths AlertStripWidget::measure(const Content& c, const std::string& value) {
    Widths w;
    const int16_t h = int16_t(sprite_.fontHeight());
    w.text = int16_t(sprite_.textWidth(c.text.c_str()));
    w.value = int16_t(sprite_.textWidth(value.c_str()));
    w.gap = value.empty() ? 0 : int16_t(h * 0.35f);
    w.unit = drawUnit(sprite_, c.unit.c_str(), 0, 0, 0, /*measureOnly=*/true);
    w.unitGap = w.unit > 0 ? int16_t(h * 0.15f) : 0;
    return w;
}

void AlertStripWidget::drawNote(const Content& c) {
    lgfx::LGFX_Sprite& s = sprite_;
    s.fillScreen(background_);  // see-through
    s.setFont(&fonts::DejaVu24);
    s.setTextSize(1.0f);
    const int16_t h = int16_t(s.fontHeight() * 1.6f), side = int16_t(h / 2);
    const float room = float(display_->viewport().bandPx(area_.y, area_.h, 10).w - 2 * side);
    s.setTextSize(std::min(1.0f, room / float(std::max<int32_t>(1, s.textWidth(c.text.c_str())))));
    const int16_t w = int16_t(s.textWidth(c.text.c_str()) + 2 * side);
    const int16_t x = int16_t((area_.w - w) / 2), y = int16_t((area_.h - h) / 2);
    s.fillRoundRect(x, y, w, h, side, c.color);
    s.fillRoundRect(x + 1, y + 1, w - 2, h - 2, side - 1, c.fill);
    s.setTextColor(c.color);
    s.setTextDatum(lgfx::textdatum_t::baseline_left);
    s.drawString(c.text.c_str(), x + side, int16_t(y + (h + s.fontHeight() * 0.72f) / 2));
}

void AlertStripWidget::show(const Content& c) {
    if (!allocated_ || (shown_ && drawnOnce_ && c == content_)) return;
    drawnOnce_ = shown_ = true;
    content_ = c;
    if (c.note) {
        drawNote(c);
        drawn(Rect{0, 0, area_.w, area_.h});
        return;
    }
    lgfx::LGFX_Sprite& s = sprite_;
    s.fillScreen(c.fill);

    // As large as the widest value allows: the large font, or the small one where that would
    // have to shrink to about its size.
    const float room = float(display_->viewport().bandPx(area_.y, area_.h, 10).w);
    const std::string& widest = c.sample.size() > c.value.size() && !c.value.empty() ? c.sample : c.value;
    float scale = 1.0f;
    for (const lgfx::IFont* font : {static_cast<const lgfx::IFont*>(&fonts::DejaVu40),
                                    static_cast<const lgfx::IFont*>(&fonts::DejaVu24)}) {
        s.setFont(font);
        s.setTextSize(1.0f);
        scale = std::min(1.0f, room / float(std::max<int16_t>(1, measure(c, widest).all())));
        if (scale > 0.65f) break;
    }
    s.setTextSize(scale);

    const Widths w = measure(c, c.value);
    const int16_t baseline = int16_t((area_.h + s.fontHeight() * 0.72f) / 2);
    int16_t x = int16_t((area_.w - w.all()) / 2);
    s.setTextColor(c.color);
    s.setTextDatum(lgfx::textdatum_t::baseline_left);
    s.drawString(c.text.c_str(), x, baseline);
    x = int16_t(x + w.text + w.gap);
    s.drawString(c.value.c_str(), x, baseline);
    drawUnit(sprite_, c.unit.c_str(), int16_t(x + w.value + w.unitGap), baseline, c.color, /*measureOnly=*/false);
    drawn(Rect{0, 0, area_.w, area_.h});
}

void AlertStripWidget::hide() {
    if (!allocated_ || !shown_) return;  // a new sprite shows nothing yet
    shown_ = false;
    sprite_.fillScreen(background_);  // see-through
    drawn(Rect{0, 0, area_.w, area_.h});
}
