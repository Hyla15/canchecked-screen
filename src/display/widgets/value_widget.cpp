#include "value_widget.h"

#include <cmath>
#include <cstring>

namespace {

constexpr const char* kDegree = "\xC2\xB0";  // UTF-8 degree sign; the GFX fonts lack it

constexpr uint16_t kBarTrack = 0x2104;
constexpr uint16_t kBarWarn = 0xFD20;
constexpr uint16_t kBarHigh = 0xF800;

bool startsWithDegree(const char* s) { return s && std::strncmp(s, kDegree, 2) == 0; }

}  // namespace

void ValueWidget::setup(DisplayDriver* display, Rect area, const char* label, const char* unit,
                        uint8_t decimals, const char* sampleText, const Style& style) {
    display_ = display;
    area_ = alignEvenInward(area);
    label_ = label ? label : "";
    unit_ = unit ? unit : "";
    decimals_ = decimals;
    sample_ = sampleText ? sampleText : "8888";
    style_ = style;
    shown_[0] = '\0';
    drawnOnce_ = false;
    shownBarPx_ = -1;
}

void ValueWidget::setBar(bool enabled, float min, float max) {
    bar_ = enabled && max > min;
    barMin_ = min;
    barMax_ = max;
    drawnOnce_ = false;
    if (allocated_) computeFontScale();
}

int16_t ValueWidget::barHeight() const {
    if (!bar_) return 0;
    int16_t h = int16_t(area_.h * 0.10f);
    if (h < 6) h = 6;
    return int16_t(h & ~1);
}

// Length of the filled part of the bar in pixels; 0 when the value is not fresh.
int16_t ValueWidget::barPixels(const dash::ValueReading& reading) const {
    if (!bar_ || reading.state != dash::ValueState::Fresh) return 0;
    float frac = (reading.value - barMin_) / (barMax_ - barMin_);
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    const int16_t inner = int16_t(area_.w * 0.88f);
    return int16_t(frac * inner);
}

bool ValueWidget::setColors(uint16_t valueColor, uint16_t background) {
    if (valueColor == style_.valueColor && background == style_.background) return false;
    style_.valueColor = valueColor;
    style_.background = background;
    return true;
}

bool ValueWidget::setAlertText(const char* text) {
    const char* t = text ? text : "";
    if (std::strncmp(t, alertText_, sizeof alertText_ - 1) == 0) return false;
    std::strncpy(alertText_, t, sizeof alertText_ - 1);
    alertText_[sizeof alertText_ - 1] = '\0';
    return true;
}

bool ValueWidget::allocate() {
    if (display_ == nullptr || area_.empty()) return false;
    // Internal RAM is kept for Wi-Fi and the web server: only tiny sprites go there. PSRAM is
    // fast enough for drawing digits, and the driver copies sprites out in bands anyway.
    allocated_ = display_->createSprite(sprite_, area_.w, area_.h, size_t(area_.w) * area_.h * 2 > 4 * 1024);
    if (allocated_) computeFontScale();
    return allocated_;
}

void ValueWidget::computeFontScale() {
    const int16_t labelH = int16_t(area_.h * style_.labelHeightFrac);
    const int16_t valueH = int16_t(area_.h - labelH - barHeight());

    sprite_.setFont(style_.labelFont);
    sprite_.setTextSize(1.0f);
    const float labelFontH = float(sprite_.fontHeight());
    labelScale_ = labelFontH > 0 ? float(labelH) * 0.9f / labelFontH : 1.0f;

    sprite_.setFont(style_.valueFont);
    sprite_.setTextSize(1.0f);
    const float fontH = float(sprite_.fontHeight());
    const float sampleW = float(sprite_.textWidth(sample_));
    sprite_.setTextSize(labelScale_);
    sprite_.setFont(style_.labelFont);
    const float unitW = float(drawUnit(0, 0, 0, /*measureOnly=*/true));
    const float avail = float(area_.w) * 0.96f - unitW;

    float byHeight = fontH > 0 ? float(valueH) * 0.85f / fontH : 1.0f;
    float byWidth = sampleW > 0 ? avail / sampleW : byHeight;
    valueScale_ = byHeight < byWidth ? byHeight : byWidth;
    if (valueScale_ < 0.5f) valueScale_ = 0.5f;
}

// Draws (or measures) the unit at `x` with its baseline at `baseline`, using the label
// font. A leading degree sign is drawn as a small ring. Returns the width in pixels.
int16_t ValueWidget::drawUnit(int16_t x, int16_t baseline, uint16_t color, bool measureOnly) {
    if (unit_[0] == '\0') return 0;
    sprite_.setFont(style_.labelFont);
    sprite_.setTextSize(labelScale_);
    const char* rest = unit_;
    int16_t width = 0;
    const int16_t fh = int16_t(sprite_.fontHeight());
    if (startsWithDegree(unit_)) {
        const int16_t r = int16_t(fh * 0.14f) < 2 ? 2 : int16_t(fh * 0.14f);
        if (!measureOnly) {
            const int16_t cy = int16_t(baseline - fh * 0.62f);
            sprite_.drawCircle(x + r, cy, r, color);
            sprite_.drawCircle(x + r, cy, r - 1, color);
        }
        width = int16_t(2 * r + r / 2 + 1);
        rest += 2;
    }
    if (*rest) {
        if (!measureOnly) {
            sprite_.setTextColor(color);
            sprite_.setTextDatum(lgfx::textdatum_t::baseline_left);
            sprite_.drawString(rest, x + width, baseline);
        }
        width = int16_t(width + sprite_.textWidth(rest));
    }
    return width;
}

void ValueWidget::render(const char* text, bool fresh, int16_t barPx) {
    sprite_.fillSprite(style_.background);

    const int16_t labelH = int16_t(area_.h * style_.labelHeightFrac);
    const int16_t w = area_.w;

    // Label row; an alert's text takes its place, in the number's colour.
    const bool alertText = alertText_[0] != '\0';
    const char* label = alertText ? alertText_ : label_;
    if (label[0]) {
        sprite_.setFont(style_.labelFont);
        float scale = labelScale_;
        sprite_.setTextSize(scale);
        const int32_t tw = sprite_.textWidth(label);
        const float room = w * 0.92f;
        if (tw > room) {  // a long alert text: smaller rather than cut off
            scale *= room / float(tw);
            sprite_.setTextSize(scale);
        }
        sprite_.setTextColor(alertText ? style_.valueColor : style_.labelColor);
        sprite_.setTextDatum(lgfx::textdatum_t::middle_center);
        sprite_.drawString(label, w / 2, labelH / 2);
    }

    // Value + unit, centred together, sharing a baseline.
    sprite_.setFont(style_.valueFont);
    sprite_.setTextSize(valueScale_);
    const int16_t valueW = int16_t(sprite_.textWidth(text));
    const int16_t valueFontH = int16_t(sprite_.fontHeight());
    const int16_t gap = unit_[0] ? int16_t(valueFontH * 0.08f) : 0;
    const int16_t unitW = drawUnit(0, 0, 0, /*measureOnly=*/true);
    const int16_t totalW = int16_t(valueW + gap + unitW);
    const int16_t x0 = int16_t((w - totalW) / 2);
    const int16_t valueTop = labelH;
    const int16_t barH = barHeight();
    const int16_t valueRowH = int16_t(area_.h - labelH - barH);
    const int16_t baseline = int16_t(valueTop + (valueRowH + valueFontH * 0.72f) / 2);

    sprite_.setFont(style_.valueFont);
    sprite_.setTextSize(valueScale_);
    sprite_.setTextColor(fresh ? style_.valueColor : style_.staleColor);
    sprite_.setTextDatum(lgfx::textdatum_t::baseline_left);
    sprite_.drawString(text, x0, baseline);

    drawUnit(int16_t(x0 + valueW + gap), baseline, fresh ? style_.unitColor : style_.staleColor,
             /*measureOnly=*/false);

    if (barH > 0) {
        const int16_t inner = int16_t(w * 0.88f);
        const int16_t bx = int16_t((w - inner) / 2);
        const int16_t by = int16_t(area_.h - barH);
        const int16_t r = int16_t(barH / 2);
        sprite_.fillRoundRect(bx, by, inner, barH, r, kBarTrack);
        if (barPx > 0) {
            const float frac = float(barPx) / float(inner);
            const uint16_t color = frac >= 0.9f ? kBarHigh : (frac >= 0.75f ? kBarWarn : style_.barColor);
            sprite_.fillRoundRect(bx, by, barPx < barH ? barH : barPx, barH, r, color);
        }
    }

    display_->push(sprite_, area_);
}

bool ValueWidget::update(const dash::ValueReading& reading, bool force) {
    if (!allocated_) return false;

    char text[sizeof shown_];
    const bool fresh = reading.state == dash::ValueState::Fresh;
    if (fresh) {
        double v = double(reading.value);
        // Avoid "-0" / "-0.0" for values that round to zero.
        const double halfStep = 0.5 * std::pow(10.0, -int(decimals_));
        if (std::fabs(v) < halfStep) v = 0.0;
        snprintf(text, sizeof text, "%.*f", int(decimals_), v);
    } else {
        strlcpy(text, "--", sizeof text);
    }

    const int16_t barPx = barPixels(reading);
    if (!force && drawnOnce_ && fresh == shownFresh_ && barPx == shownBarPx_ &&
        std::strcmp(text, shown_) == 0) {
        return false;
    }
    render(text, fresh, barPx);
    strlcpy(shown_, text, sizeof shown_);
    shownFresh_ = fresh;
    shownBarPx_ = barPx;
    drawnOnce_ = true;
    return true;
}
