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
    peakWord_ = "";
    shownPeak_[0] = '\0';
    shownMark_ = -1;
    drawnMark_ = -1;
    alertBehind_ = dash::kNoColor;
    tints_ = drawnTints_ = Tints{};
    face_ = track_ = dash::PlateVeil{};
    inks_ = dash::PlateInks{};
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
        for (size_t i = 0; i < dash::kLookRoles; ++i) {
            uint32_t& role = shownColors_.c[i];
            if (dash::LookRole(i) == dash::LookRole::Track && inks_.trackVeil) continue;  // it is not drawn in this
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

void ValueWidget::setTints(uint32_t number, uint32_t meter) {
    const bool alert = style_.valueColor != baseValueColor_;
    const auto shown = [&](uint32_t c) {
        if (alert) return dash::kNoColor;
        return onFace() ? dash::visibleTint(c, dash::kNoColor, colors_[dash::LookRole::Face], look_.faceOpacity)
                        : dash::visibleTint(c, alertBehind_, dash::kNoColor, 0);
    };
    tints_ = Tints{shown(number), shown(meter)};
}

// The number's colour, or the meter's, where it is `own` without a gradient or an alert.
uint16_t ValueWidget::numberColor(uint16_t own) const {
    if (style_.valueColor != baseValueColor_) return style_.valueColor;
    return tints_.number != dash::kNoColor ? dash::toRgb565(tints_.number) : own;
}

uint16_t ValueWidget::meterColor(uint16_t own) const {
    if (style_.valueColor != baseValueColor_) return style_.valueColor;
    return tints_.meter != dash::kNoColor ? dash::toRgb565(tints_.meter) : own;
}

void ValueWidget::setAlertText(const char* text) {
    const char* t = text ? text : "";
    if (alertText_ == t) return;
    alertText_ = t;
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

// Where the digits in `place` stand. With the value's font in use.
int16_t ValueWidget::digitsBaseline(const Rect& place) { return int16_t(place.y + (place.h + sprite_.fontHeight() * 0.72f) / 2); }

// The value and its unit in `place` (placeDigits()), sharing a baseline.
void ValueWidget::drawDigits(const Rect& place, uint16_t valueColor, uint16_t unitColor) {
    lgfx::LGFX_Sprite& s = sprite_;
    useValueFont();
    const int16_t baseline = digitsBaseline(place);
    const int16_t unitX = int16_t(place.x + s.textWidth(shown_) + unitGap());
    s.setTextColor(valueColor);
    s.setTextDatum(lgfx::textdatum_t::baseline_left);
    s.drawString(shown_, place.x, baseline);
    drawOwnUnit(s, unitX, baseline, unitColor);
}

namespace {

// How far the characters of a text reach above and below its baseline, in pixels of the font as it is.
void reachOf(const lgfx::GFXfont& font, const char* text, int& top, int& bottom) {
    for (; *text != '\0'; ++text) {
        const uint8_t c = uint8_t(*text);
        if (c < font.first || c > font.last) continue;
        const lgfx::GFXglyph& g = font.glyph[c - font.first];
        top = std::min<int>(top, g.yOffset);
        bottom = std::max<int>(bottom, g.yOffset + g.height);
    }
}

}  // namespace

// The part of the number to draw again now that it goes to `place`: all of it, or, when it
// keeps its place and size, from the first character that differs (a digit is as wide as any other).
Rect ValueWidget::changedDigits(const Rect& place) {
    constexpr int16_t kRoom = 4;  // a glyph may stick out of its width
    Rect part = dash::unite(digits_, place);
    if (place.x == digits_.x && place.w == digits_.w && digitsScale_ == drawnScale_ && shownFresh_ == drawnFresh_ && tints_.number == drawnTints_.number) {
        char same[sizeof shown_] = {};
        for (size_t i = 0; shown_[i] != '\0' && shown_[i] == drawnText_[i]; ++i) same[i] = shown_[i];
        useValueFont();
        const int16_t skip = int16_t(sprite_.textWidth(same));
        // Only the rows that the digits reach: the row of a large number is a good deal higher.
        int top = 0, bottom = 0;
        for (const char* text : {drawnText_, shown_}) reachOf(*style_.valueFont, text, top, bottom);
        const int16_t baseline = digitsBaseline(place);
        const int16_t y = int16_t(baseline + std::floor(float(top) * digitsScale_) - 1);
        part = Rect{int16_t(place.x + skip), y, int16_t(sprite_.textWidth(shown_) - skip),
                    int16_t(baseline + std::ceil(float(bottom) * digitsScale_) + 1 - y)};
    }
    return Rect{int16_t(part.x - kRoom), part.y, int16_t(part.w + 2 * kRoom), part.h};
}

// The label, or an alert's text in the number's colour; behind the label the room for a peak.
// Together they go to the left, in the middle or to the right of the row (Style::labelAlign).
void ValueWidget::drawLabelRow(int16_t height) {
    lgfx::LGFX_Sprite& s = sprite_;
    const int16_t w = area_.w;
    const bool alertText = !alertText_.empty();
    const char* label = alertText ? alertText_.c_str() : label_;
    const bool peak = !alertText && peakWord_[0] != '\0';
    const std::string widest = std::string(" ") + peakWord_ + " " + sample_;
    s.setFont(style_.labelFont);
    peakScale_ = labelScale_;
    s.setTextSize(peakScale_);
    const float room = w * 0.92f;
    const int32_t wanted = s.textWidth(label) + (peak ? s.textWidth(widest.c_str()) : 0);
    if (wanted > room) {  // smaller rather than cut off
        peakScale_ = labelScale_ * room / float(wanted);
        s.setTextSize(peakScale_);
    }
    const int16_t labelW = int16_t(s.textWidth(label));
    const int16_t peakW = peak ? int16_t(s.textWidth(widest.c_str())) : int16_t(0);
    const int side = int(w - room) / 2;
    int middle2 = w - peakW;  // twice the middle of the label
    if (style_.labelAlign == dash::LabelAlign::Left) middle2 = 2 * side + labelW;
    if (style_.labelAlign == dash::LabelAlign::Right) middle2 = 2 * (w - side - peakW) - labelW;
    s.setTextColor(alertText ? style_.valueColor : readable(style_.labelColor));
    s.setTextDatum(lgfx::textdatum_t::middle_center);
    s.drawString(label, middle2 / 2, height / 2);
    peakBox_ = Rect{int16_t((middle2 + labelW) / 2), 0, peakW, height};
}

// The highest or lowest value, in its room behind the label.
void ValueWidget::drawPeak() {
    if (peakBox_.empty()) return;
    lgfx::LGFX_Sprite& s = sprite_;
    if (drawnOnce_) clear(peakBox_);
    const std::string text = std::string(" ") + peakWord_ + " " + shownPeak_;
    s.setFont(style_.labelFont);
    s.setTextSize(peakScale_);
    const int32_t w = s.textWidth(text.c_str());
    if (w > peakBox_.w) s.setTextSize(peakScale_ * float(peakBox_.w) / float(w));
    s.setTextColor(readable(style_.unitColor));
    // On the right the row ends where the number does, however long it is.
    const bool right = style_.labelAlign == dash::LabelAlign::Right;
    s.setTextDatum(right ? lgfx::textdatum_t::middle_right : lgfx::textdatum_t::middle_left);
    s.drawString(text.c_str(), right ? peakBox_.right() : peakBox_.x, peakBox_.h / 2);
    drawn(peakBox_);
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
        drawLabelRow(labelH);
        drawn(Rect{0, 0, w, area_.h});
    }
    if (!drawnOnce_ || std::strcmp(shownPeak_, drawnPeak_) != 0) drawPeak();
    if (!drawnOnce_ || textChanged()) {
        const Rect place = placeDigits(row);
        if (drawnOnce_) {
            number = dash::intersection(changedDigits(place), row);
            clear(number);
        }
        s.setClipRect(number.x, number.y, number.w, number.h);
        drawDigits(place, shownFresh_ ? numberColor(style_.valueColor) : readable(style_.staleColor),
                   readable(shownFresh_ ? style_.unitColor : style_.staleColor));
        s.clearClipRect();
        drawn(number);
        digits_ = place;
        drawnScale_ = digitsScale_;
    }

    if (barH > 0 && (!drawnOnce_ || shownBarPx_ != drawnBarPx_ || tints_.meter != drawnTints_.meter)) {
        const Rect bar{int16_t((w - barWidth()) / 2), int16_t(area_.h - barH), barWidth(), barH};
        const int16_t r = int16_t(barH / 2);
        s.fillRoundRect(bar.x, bar.y, bar.w, barH, r, kBarTrack);
        if (shownBarPx_ > 0) {
            const float frac = float(shownBarPx_) / float(bar.w);
            const uint16_t color = tints_.meter != dash::kNoColor ? dash::toRgb565(tints_.meter)
                                   : (frac >= 0.9f ? kBarHigh : (frac >= 0.75f ? kBarWarn : style_.barColor));
            s.fillRoundRect(bar.x, bar.y, std::max(shownBarPx_, barH), barH, r, color);
        }
        drawnBarPx_ = shownBarPx_;
        drawn(bar);
    }
}

// Takes a reading; true when it changes what is shown.
bool ValueWidget::take(const dash::ValueReading& reading, const dash::ValueReading* needle,
                       const dash::ValueReading& peak) {
    const std::string text = dash::valueText(reading, decimals_);
    const bool fresh = reading.state == dash::ValueState::Fresh;

    const int16_t barPx = barPixels(reading);
    const int16_t needlePos = scalePosition(needle ? *needle : reading);
    const bool hasPeak = peakWord_[0] != '\0';
    const int16_t markPos = hasPeak ? scalePosition(peak) : int16_t(-1);
    const std::string peakText = hasPeak && !gauge_ ? dash::valueText(peak, decimals_) : "";
    if (drawnOnce_ && fresh == shownFresh_ && barPx == shownBarPx_ && needlePos == shownNeedle_ &&
        markPos == shownMark_ && text == shown_ && peakText == shownPeak_ && tints_.number == drawnTints_.number &&
        tints_.meter == drawnTints_.meter) {
        return false;
    }
    strlcpy(shownPeak_, peakText.c_str(), sizeof shownPeak_);
    shownMark_ = markPos;
    strlcpy(shown_, text.c_str(), sizeof shown_);
    shownFresh_ = fresh;
    shownBarPx_ = barPx;
    shownNeedle_ = needlePos;
    return true;
}

void ValueWidget::update(const dash::ValueReading& reading, const dash::ValueReading* needle,
                         const dash::ValueReading& peak) {
    if (!allocated_ || !take(reading, needle, peak)) return;
    if (gauge_) {
        drawGauge();
    } else {
        drawNumber();
    }
    drawnOnce_ = true;
    strlcpy(drawnText_, shown_, sizeof drawnText_);
    strlcpy(drawnPeak_, shownPeak_, sizeof drawnPeak_);
    drawnFresh_ = shownFresh_;
    drawnTints_ = tints_;
}
