#include "value_widget.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iterator>

#include "dashcore/layout.h"

namespace {

constexpr uint16_t kBarTrack = 0x2104;
constexpr uint16_t kBarWarn = 0xFD20;
constexpr uint16_t kBarHigh = 0xF800;

}  // namespace

void ValueWidget::setup(DisplayDriver* display, Rect area, const char* label, const char* unit,
                        uint8_t decimals, const char* sampleText, const Style& style) {
    place(display, area);
    label_ = label ? label : "";
    unit_ = unit ? unit : "";
    decimals_ = decimals;
    sample_ = sampleText ? sampleText : "8888";
    style_ = style;
    shown_[0] = '\0';
    shownBarPx_ = -1;
    gaugeStyle_ = dash::WidgetStyle::Number;
    gauge_ = false;
    zones_.clear();
    look_ = dash::GaugeLook{};
    dial_.deleteSprite();
    dialOk_ = false;
    shownNeedle_ = -1;
    drawnNeedle_ = -1;
    drawnText_[0] = '\0';
    alertBehind_ = dash::kNoColor;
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

int16_t ValueWidget::barWidth() const { return int16_t(area_.w * 0.88f); }

// Length of the filled part of the bar in pixels; 0 when the value is not fresh.
int16_t ValueWidget::barPixels(const dash::ValueReading& reading) const {
    if (!bar_ || reading.state != dash::ValueState::Fresh) return 0;
    float frac = (reading.value - barMin_) / (barMax_ - barMin_);
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    return int16_t(frac * barWidth());
}

void ValueWidget::setColors(const dash::ValueColors& c, uint16_t seeThrough) {
    const uint16_t valueColor = dash::toRgb565(c.number);
    const uint16_t background = c.filled ? dash::toRgb565(c.fill) : seeThrough;
    const bool texts = c.alertBehind != alertBehind_ && setAlertBehind(c.alertBehind);
    if (valueColor == style_.valueColor && background == background_ && !texts) return;
    style_.valueColor = valueColor;
    setBackground(background);
    drawnOnce_ = false;
    dialOk_ = false;  // the dial's background (and an alert text's colour) changed
}

// True when the label, the unit or the dial gets other colours with it: usually they stay as they
// are, and a flashing screen must not make every widget draw itself again.
bool ValueWidget::setAlertBehind(uint32_t color) {
    const auto texts = [this] {
        return std::array<uint16_t, 3>{readable(style_.labelColor), readable(style_.unitColor), readable(style_.staleColor)};
    };
    const auto before = texts();
    const dash::LookColors dialBefore = shownColors_;
    alertBehind_ = color;
    shownColors_ = colors_;
    if (gauge_ && !onFace() && color != dash::kNoColor) {
        for (uint32_t& role : shownColors_.c) {
            if (role != dash::kNoColor) role = dash::readableOn(role, color);
        }
    }
    return texts() != before || !std::equal(std::begin(shownColors_.c), std::end(shownColors_.c), std::begin(dialBefore.c));
}

// `color` as it can be read with an alert's colour behind it. What lies on a dial's own face
// needs no help.
uint16_t ValueWidget::readable(uint16_t color) const {
    if (alertBehind_ == dash::kNoColor || onFace()) return color;
    return dash::toRgb565(dash::readableOn(dash::toRgb888(color), alertBehind_));
}

void ValueWidget::setAlertText(const char* text) {
    const char* t = text ? text : "";
    if (std::strncmp(t, alertText_, sizeof alertText_ - 1) == 0) return;
    std::strncpy(alertText_, t, sizeof alertText_ - 1);
    alertText_[sizeof alertText_ - 1] = '\0';
    drawnOnce_ = false;
    dialOk_ = false;  // the label is part of the dial
}

void ValueWidget::spriteReady() {
    // A gauge keeps its static part in PSRAM; without room it redraws all of it each time.
    dialOk_ = false;
    if (!gauge_ || !display_->createSprite(dial_, area_.w, area_.h, true)) dial_.deleteSprite();
    computeFontScale();
}

void ValueWidget::computeFontScale() {
    if (gauge_) {
        computeGaugeScale();
        return;
    }
    lgfx::LGFX_Sprite& s = sprite_;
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
    const float unitW = float(unitWidth());
    const float avail = float(area_.w) * 0.96f - unitW;

    float byHeight = fontH > 0 ? float(valueH) * 0.85f / fontH : 1.0f;
    float byWidth = sampleW > 0 ? avail / sampleW : byHeight;
    valueScale_ = std::max(0.5f, std::min(byHeight, byWidth));
    valueScale_ = scaleFor(sample_, area_.w);
}

// drawUnit() for its own unit, in the label font.
int16_t ValueWidget::drawOwnUnit(lgfx::LGFX_Sprite& s, int16_t x, int16_t baseline, uint16_t color) {
    s.setFont(style_.labelFont);
    s.setTextSize(labelScale_);
    return drawUnit(s, unit_, x, baseline, color, /*measureOnly=*/false);
}

// How wide that is. Leaves the sprite in the label font.
int16_t ValueWidget::unitWidth() {
    sprite_.setFont(style_.labelFont);
    sprite_.setTextSize(labelScale_);
    return drawUnit(sprite_, unit_, 0, 0, 0, /*measureOnly=*/true);
}

void ValueWidget::useValueFont() {
    sprite_.setFont(style_.valueFont);
    sprite_.setTextSize(digitsScale_);
}

// The size at which `text` with the unit fits in `room` pixels: valueScale_, or smaller for a
// number wider than the sample. Cut off it would read as another number: 12500 as 2500.
float ValueWidget::scaleFor(const char* text, int16_t room) {
    const float forNumber = float(room - unitWidth());
    digitsScale_ = valueScale_;
    useValueFont();
    const float w = float(sprite_.textWidth(text) + unitGap());
    return w > forNumber && forNumber > 0 ? valueScale_ * forNumber / w : valueScale_;
}

// Where the value with its unit goes, centred in `box`: as wide as they are, as high as the box.
// Sets the size of the number (useValueFont()).
Rect ValueWidget::placeDigits(const Rect& box) {
    digitsScale_ = scaleFor(shown_, box.w);
    const int16_t unitW = unitWidth();
    useValueFont();
    const int16_t w = int16_t(sprite_.textWidth(shown_) + unitGap() + unitW);
    return Rect{int16_t(box.x + (box.w - w) / 2), box.y, w, box.h};
}

// Between the value and its unit. With the value's font in use.
int16_t ValueWidget::unitGap() { return unit_[0] ? int16_t(sprite_.fontHeight() * 0.08f) : 0; }

// The value and its unit in `place` (placeDigits()), sharing a baseline.
void ValueWidget::drawDigits(const Rect& place, uint16_t valueColor, uint16_t unitColor) {
    lgfx::LGFX_Sprite& s = sprite_;
    useValueFont();
    const int16_t baseline = int16_t(place.y + (place.h + s.fontHeight() * 0.72f) / 2);
    const int16_t unitX = int16_t(place.x + s.textWidth(shown_) + unitGap());
    s.setTextColor(valueColor);
    s.setTextDatum(lgfx::textdatum_t::baseline_left);
    s.drawString(shown_, place.x, baseline);
    drawOwnUnit(s, unitX, baseline, unitColor);
}

// The part of the number to draw again now that it goes to `place`: all of it, or, when it
// keeps its place and size, from the first character that differs (a digit is as wide as any other).
Rect ValueWidget::changedDigits(const Rect& place) {
    constexpr int16_t kRoom = 4;  // a glyph may stick out of its width
    Rect part = dash::unite(digits_, place);
    if (place.x == digits_.x && place.w == digits_.w && digitsScale_ == drawnScale_ && shownFresh_ == drawnFresh_) {
        char same[sizeof shown_] = {};
        for (size_t i = 0; shown_[i] != '\0' && shown_[i] == drawnText_[i]; ++i) same[i] = shown_[i];
        useValueFont();
        const int16_t skip = int16_t(sprite_.textWidth(same));
        part = Rect{int16_t(place.x + skip), place.y, int16_t(sprite_.textWidth(shown_) - skip), place.h};
    }
    return Rect{int16_t(part.x - kRoom), part.y, int16_t(part.w + 2 * kRoom), part.h};
}

void ValueWidget::drawNumber() {
    lgfx::LGFX_Sprite& s = sprite_;
    const int16_t w = area_.w;
    const int16_t labelH = int16_t(area_.h * style_.labelHeightFrac);
    const int16_t barH = barHeight();
    const Rect row{0, labelH, w, int16_t(area_.h - labelH - barH)};  // the value's

    Rect number = row;  // what is drawn again of it
    if (!drawnOnce_) {
        s.fillScreen(background_);
        // Label row; an alert's text takes its place, in the number's colour.
        const bool alertText = alertText_[0] != '\0';
        const char* label = alertText ? alertText_ : label_;
        s.setFont(style_.labelFont);
        s.setTextSize(labelScale_);
        const int32_t tw = s.textWidth(label);
        const float room = w * 0.92f;
        if (tw > room) s.setTextSize(labelScale_ * room / float(tw));  // a long alert text: smaller rather than cut off
        s.setTextColor(alertText ? style_.valueColor : readable(style_.labelColor));
        s.setTextDatum(lgfx::textdatum_t::middle_center);
        s.drawString(label, w / 2, labelH / 2);
        drawn(Rect{0, 0, w, area_.h});
    }
    if (!drawnOnce_ || textChanged()) {
        const Rect place = placeDigits(row);
        if (drawnOnce_) {
            number = dash::intersection(changedDigits(place), row);
            s.fillRect(number.x, number.y, number.w, number.h, background_);
        }
        s.setClipRect(number.x, number.y, number.w, number.h);
        drawDigits(place, shownFresh_ ? style_.valueColor : readable(style_.staleColor),
                   readable(shownFresh_ ? style_.unitColor : style_.staleColor));
        s.clearClipRect();
        drawn(number);
        digits_ = place;
        drawnScale_ = digitsScale_;
    }

    if (barH > 0 && (!drawnOnce_ || shownBarPx_ != drawnBarPx_)) {
        const Rect bar{int16_t((w - barWidth()) / 2), int16_t(area_.h - barH), barWidth(), barH};
        const int16_t r = int16_t(barH / 2);
        s.fillRoundRect(bar.x, bar.y, bar.w, barH, r, kBarTrack);
        if (shownBarPx_ > 0) {
            const float frac = float(shownBarPx_) / float(bar.w);
            const uint16_t color = frac >= 0.9f ? kBarHigh : (frac >= 0.75f ? kBarWarn : style_.barColor);
            s.fillRoundRect(bar.x, bar.y, std::max(shownBarPx_, barH), barH, r, color);
        }
        drawnBarPx_ = shownBarPx_;
        drawn(bar);
    }
}

// Takes a reading; true when it changes what is shown.
bool ValueWidget::take(const dash::ValueReading& reading, const dash::ValueReading* needle) {
    const std::string text = dash::valueText(reading, decimals_);
    const bool fresh = reading.state == dash::ValueState::Fresh;

    const int16_t barPx = barPixels(reading);
    int16_t needlePos = -1;
    if (gauge_) {
        const dash::ValueReading& n = needle ? *needle : reading;
        if (n.state == dash::ValueState::Fresh) {
            needlePos = int16_t(std::lround(dash::gaugeFraction(n.value, scale_) * needleSteps_));
        }
    }
    if (drawnOnce_ && fresh == shownFresh_ && barPx == shownBarPx_ && needlePos == shownNeedle_ &&
        text == shown_) {
        return false;
    }
    strlcpy(shown_, text.c_str(), sizeof shown_);
    shownFresh_ = fresh;
    shownBarPx_ = barPx;
    shownNeedle_ = needlePos;
    return true;
}

void ValueWidget::update(const dash::ValueReading& reading, const dash::ValueReading* needle) {
    if (!allocated_ || !take(reading, needle)) return;
    if (gauge_) {
        drawGauge();
    } else {
        drawNumber();
    }
    drawnOnce_ = true;
    strlcpy(drawnText_, shown_, sizeof drawnText_);
    drawnFresh_ = shownFresh_;
}
