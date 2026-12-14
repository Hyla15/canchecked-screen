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
    fill_ = Fill{nullptr, style.background};
    shown_[0] = '\0';
    drawnOnce_ = false;
    shownBarPx_ = -1;
    allocated_ = false;
    shared_ = false;
    target_ = nullptr;
    gaugeStyle_ = dash::WidgetStyle::Number;
    gauge_ = false;
    zones_.clear();
    look_ = dash::GaugeLook{};
    dial_.deleteSprite();
    dialOk_ = false;
    dialKept_ = false;
    fullRedraw_ = true;
    shownNeedle_ = -1;
    drawnNeedle_ = -1;
    drawnText_[0] = '\0';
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

bool ValueWidget::setColors(uint16_t valueColor, const Fill& background) {
    const uint16_t solid = background.backdrop != nullptr ? background.backdrop->color() : background.color;
    if (valueColor == style_.valueColor && background == fill_ && solid == style_.background) return false;
    style_.valueColor = valueColor;
    style_.background = solid;
    fill_ = background;
    dialOk_ = false;  // the dial's background (and an alert text's colour) changed
    return true;
}

bool ValueWidget::setAlertText(const char* text) {
    const char* t = text ? text : "";
    if (std::strncmp(t, alertText_, sizeof alertText_ - 1) == 0) return false;
    std::strncpy(alertText_, t, sizeof alertText_ - 1);
    alertText_[sizeof alertText_ - 1] = '\0';
    dialOk_ = false;  // the label is part of the dial
    return true;
}

bool ValueWidget::allocate() {
    if (display_ == nullptr || area_.empty()) return false;
    // Internal RAM is kept for Wi-Fi and the web server: only tiny sprites go there. PSRAM is
    // fast enough for drawing digits, and the driver copies sprites out in bands anyway.
    allocated_ = display_->createSprite(sprite_, area_.w, area_.h, size_t(area_.w) * area_.h * 2 > 4 * 1024);
    shared_ = false;
    dialKept_ = false;
    target_ = &sprite_;
    canvasArea_ = area_;
    ox_ = 0;
    oy_ = 0;
    dialOk_ = false;
    fullRedraw_ = true;
    // A gauge keeps its static part in PSRAM; without room it redraws all of it each time.
    if (allocated_ && gauge_ && !display_->createSprite(dial_, area_.w, area_.h, true)) dial_.deleteSprite();
    if (allocated_) computeFontScale();
    return allocated_;
}

bool ValueWidget::attach(lgfx::LGFX_Sprite* canvas, int16_t ox, int16_t oy, const Rect& canvasArea) {
    if (canvas == nullptr || area_.empty()) return false;
    canvasArea_ = canvasArea;
    sprite_.deleteSprite();
    dial_.deleteSprite();
    dialOk_ = false;
    dialKept_ = false;
    fullRedraw_ = true;
    shared_ = true;
    target_ = canvas;
    ox_ = ox;
    oy_ = oy;
    allocated_ = true;
    computeFontScale();
    return true;
}

void ValueWidget::computeFontScale() {
    if (gauge_) {
        computeGaugeScale();
        return;
    }
    lgfx::LGFX_Sprite& s = *target_;
    const int16_t labelH = int16_t(area_.h * style_.labelHeightFrac);
    const int16_t valueH = int16_t(area_.h - labelH - barHeight());

    s.setFont(style_.labelFont);
    s.setTextSize(1.0f);
    const float labelFontH = float(s.fontHeight());
    labelScale_ = labelFontH > 0 ? float(labelH) * 0.9f / labelFontH : 1.0f;

    s.setFont(style_.valueFont);
    s.setTextSize(1.0f);
    const float fontH = float(s.fontHeight());
    const float sampleW = float(s.textWidth(sample_));
    s.setTextSize(labelScale_);
    s.setFont(style_.labelFont);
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
    lgfx::LGFX_Sprite& s = *target_;
    s.setFont(style_.labelFont);
    s.setTextSize(labelScale_);
    const char* rest = unit_;
    int16_t width = 0;
    const int16_t fh = int16_t(s.fontHeight());
    if (startsWithDegree(unit_)) {
        const int16_t r = int16_t(fh * 0.14f) < 2 ? 2 : int16_t(fh * 0.14f);
        if (!measureOnly) {
            const int16_t cy = int16_t(baseline - fh * 0.62f);
            s.drawCircle(x + r, cy, r, color);
            s.drawCircle(x + r, cy, r - 1, color);
        }
        width = int16_t(2 * r + r / 2 + 1);
        rest += 2;
    }
    if (*rest) {
        if (!measureOnly) {
            s.setTextColor(color);
            s.setTextDatum(lgfx::textdatum_t::baseline_left);
            s.drawString(rest, x + width, baseline);
        }
        width = int16_t(width + s.textWidth(rest));
    }
    return width;
}

void ValueWidget::draw(const Fill& canvas, bool push) {
    if (!allocated_ || target_ == nullptr) return;
    if (gauge_) {
        drawGauge(canvas, push);
        return;
    }
    lgfx::LGFX_Sprite& s = *target_;
    const char* text = shown_;
    const bool fresh = shownFresh_;
    const int16_t barPx = shownBarPx_;
    const int16_t w = area_.w;
    if (!shared_ || fill_ != canvas) fill_.paint(s, canvasArea_, drawnArea());  // shared: an alert's background

    const int16_t labelH = int16_t(area_.h * style_.labelHeightFrac);

    // Label row; an alert's text takes its place, in the number's colour.
    const bool alertText = alertText_[0] != '\0';
    const char* label = alertText ? alertText_ : label_;
    if (label[0] && !clipMisses(s, ox_ - 4, oy_ - 4, w + 8, labelH + 8)) {
        s.setFont(style_.labelFont);
        float scale = labelScale_;
        s.setTextSize(scale);
        const int32_t tw = s.textWidth(label);
        const float room = w * 0.92f;
        if (tw > room) {  // a long alert text: smaller rather than cut off
            scale *= room / float(tw);
            s.setTextSize(scale);
        }
        s.setTextColor(alertText ? style_.valueColor : style_.labelColor);
        s.setTextDatum(lgfx::textdatum_t::middle_center);
        s.drawString(label, ox_ + w / 2, oy_ + labelH / 2);
    }

    // Value + unit, centred together, sharing a baseline.
    s.setFont(style_.valueFont);
    s.setTextSize(valueScale_);
    const int16_t valueW = int16_t(s.textWidth(text));
    const int16_t valueFontH = int16_t(s.fontHeight());
    const int16_t gap = unit_[0] ? int16_t(valueFontH * 0.08f) : 0;
    const int16_t unitW = drawUnit(0, 0, 0, /*measureOnly=*/true);
    const int16_t totalW = int16_t(valueW + gap + unitW);
    const int16_t x0 = int16_t(ox_ + (w - totalW) / 2);
    const int16_t valueTop = labelH;
    const int16_t barH = barHeight();
    const int16_t valueRowH = int16_t(area_.h - labelH - barH);
    const int16_t baseline = int16_t(oy_ + valueTop + (valueRowH + valueFontH * 0.72f) / 2);

    if (!clipMisses(s, ox_ - 4, int16_t(baseline - valueFontH) - 4, w + 8, int16_t(valueFontH * 1.4f) + 8)) {
        s.setFont(style_.valueFont);
        s.setTextSize(valueScale_);
        s.setTextColor(fresh ? style_.valueColor : style_.staleColor);
        s.setTextDatum(lgfx::textdatum_t::baseline_left);
        s.drawString(text, x0, baseline);

        drawUnit(int16_t(x0 + valueW + gap), baseline, fresh ? style_.unitColor : style_.staleColor,
                 /*measureOnly=*/false);
    }

    if (barH > 0) {
        const int16_t inner = int16_t(w * 0.88f);
        const int16_t bx = int16_t(ox_ + (w - inner) / 2);
        const int16_t by = int16_t(oy_ + area_.h - barH);
        const int16_t r = int16_t(barH / 2);
        s.fillRoundRect(bx, by, inner, barH, r, kBarTrack);
        if (barPx > 0) {
            const float frac = float(barPx) / float(inner);
            const uint16_t color = frac >= 0.9f ? kBarHigh : (frac >= 0.75f ? kBarWarn : style_.barColor);
            s.fillRoundRect(bx, by, barPx < barH ? barH : barPx, barH, r, color);
        }
    }

    if (!shared_ && push) display_->push(sprite_, area_);
}

bool ValueWidget::refresh(const dash::ValueReading& reading, bool force, const dash::ValueReading* needle) {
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
    int16_t needlePos = -1;
    if (gauge_) {
        const dash::ValueReading& n = needle ? *needle : reading;
        if (n.state == dash::ValueState::Fresh) {
            needlePos = int16_t(std::lround(dash::gaugeFraction(n.value, scale_) * needleSteps_));
        }
    }
    if (!force && drawnOnce_ && fresh == shownFresh_ && barPx == shownBarPx_ && needlePos == shownNeedle_ &&
        std::strcmp(text, shown_) == 0) {
        return false;
    }
    strlcpy(shown_, text, sizeof shown_);
    shownFresh_ = fresh;
    shownBarPx_ = barPx;
    shownNeedle_ = needlePos;
    if (force || !drawnOnce_) fullRedraw_ = true;
    drawnOnce_ = true;
    return true;
}

bool ValueWidget::update(const dash::ValueReading& reading, bool force, const dash::ValueReading* needle) {
    if (!refresh(reading, force, needle)) return false;
    draw(fill_);
    return true;
}
