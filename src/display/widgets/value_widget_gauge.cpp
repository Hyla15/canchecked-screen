// ValueWidget as an analog gauge (style "gauge" or "both"); see value_widget.h. The
// geometry, ticks and zones come from dashcore/gauge.h, which the host tests check.

#include <algorithm>
#include <cmath>
#include <cstring>

#include "value_widget.h"

namespace {

constexpr float kNeedleLength = 0.86f;  // tip, from the centre (x radius)
constexpr float kNeedleTail = 0.10f;    // behind the centre
constexpr float kHub = 0.075f;

int32_t px(float v) { return int32_t(std::lround(v)); }

const lgfx::IFont* digitsFont(int16_t h) {
    return h >= 110 ? &fonts::DejaVu72 : (h >= 70 ? &fonts::DejaVu56 : &fonts::DejaVu40);
}

}  // namespace

void ValueWidget::setGauge(dash::WidgetStyle style, const dash::GaugeScale& scale, const std::vector<Zone>& zones,
                           uint16_t needleColor) {
    gaugeStyle_ = style;
    scale_ = scale;
    zones_ = zones;
    needleColor_ = needleColor;
    gauge_ = false;
    if (dash::hasDial(style)) {
        geo_ = dash::gaugeGeometry(area_.w, area_.h, style);
        gauge_ = geo_.valid();
    }
    if (gauge_) {
        ticks_ = dash::gaugeTicks(scale_, dash::gaugeMaxIntervals(geo_.r));
        tickLabels_ = dash::gaugeTickLabels(geo_.r);
        // About one needle position per pixel the tip travels.
        const float travel = geo_.sweep * 3.14159265f / 180.0f * geo_.r * kNeedleLength;
        needleSteps_ = int16_t(std::max(32.0f, std::min(2000.0f, travel)));
        if (style == dash::WidgetStyle::Both) style_.valueFont = digitsFont(geo_.number.h);
        style_.labelFont = geo_.label.h >= 34 ? &fonts::DejaVu24 : &fonts::DejaVu18;
        bar_ = false;
    }
    baseValueColor_ = style_.valueColor;
    dialOk_ = false;
    fullRedraw_ = true;
    drawnOnce_ = false;
    if (allocated_) computeFontScale();
}

void ValueWidget::computeGaugeScale() {
    lgfx::LGFX_Sprite& s = *target_;

    // The label (with the unit when there are no digits), as large as its row allows.
    s.setFont(style_.labelFont);
    s.setTextSize(1.0f);
    const float labelFontH = float(s.fontHeight());
    labelScale_ = labelFontH > 0 ? float(geo_.label.h) * 0.9f / labelFontH : 1.0f;
    s.setTextSize(labelScale_);
    float labelW = float(s.textWidth(label_));
    if (gaugeStyle_ == dash::WidgetStyle::Gauge && unit_[0]) {
        labelW += labelFontH * labelScale_ * 0.25f + float(drawUnit(0, 0, 0, /*measureOnly=*/true));
    }
    const float room = float(geo_.label.w) * 0.96f;
    if (labelW > room) labelScale_ *= room / labelW;
    if (labelScale_ < 0.4f) labelScale_ = 0.4f;

    // The digits (style Both): as large as the opening allows for the widest text.
    if (gaugeStyle_ == dash::WidgetStyle::Both) {
        const float unitW = float(drawUnit(0, 0, 0, /*measureOnly=*/true));
        s.setFont(style_.valueFont);
        s.setTextSize(1.0f);
        const float fontH = float(s.fontHeight());
        const float sampleW = float(s.textWidth(sample_));
        const float byHeight = fontH > 0 ? float(geo_.number.h) * 0.9f / fontH : 1.0f;
        const float byWidth = sampleW > 0 ? (float(geo_.number.w) * 0.96f - unitW) / sampleW : byHeight;
        valueScale_ = std::max(0.3f, std::min(byHeight, byWidth));
    }

    // Tick numbers.
    const float tickH = std::max(8.0f, geo_.r * 0.1f);
    tickFont_ = tickH >= 22 ? &fonts::DejaVu24 : (tickH >= 14 ? &fonts::DejaVu18 : &fonts::DejaVu12);
    s.setFont(tickFont_);
    s.setTextSize(1.0f);
    const float fontH = float(s.fontHeight());
    tickScale_ = fontH > 0 ? tickH / fontH : 1.0f;
}

float ValueWidget::needleFraction(int16_t position) const {
    return position < 0 ? 0.0f : float(position) / float(needleSteps_);
}

// The static part: zones, the edge of the scale, ticks with their numbers, and the label.
void ValueWidget::drawDial(lgfx::LGFX_Sprite& s, int16_t ox, int16_t oy) {
    const float r = geo_.r;
    const int32_t cx = px(ox + geo_.cx);
    const int32_t cy = px(oy + geo_.cy);
    const float start = geo_.start;
    const float end = geo_.start + geo_.sweep;

    // Zones along the outer edge, under the ticks.
    for (const Zone& z : zones_) {
        s.fillArc(cx, cy, px(r), px(r * 0.9f), dash::gaugeAngle(geo_, z.from), dash::gaugeAngle(geo_, z.to), z.color);
    }
    const int32_t edge = std::max<int32_t>(2, px(r * 0.018f));
    s.fillArc(cx, cy, px(r), px(r) - edge, start, end, style_.labelColor);

    const float majorLen = r * 0.13f;
    if (ticks_.majors > 0) {
        const float minorLen = r * 0.065f;
        const float majorW = std::max(1.0f, r * 0.012f);
        const float minorW = std::max(0.6f, r * 0.006f);
        const double minorStep = ticks_.step / ticks_.minors;
        const int firstMinor = int(std::ceil((scale_.min - ticks_.first) / minorStep - 1e-4));
        const int lastMinor = int(std::floor((scale_.max - ticks_.first) / minorStep + 1e-4));
        for (int i = firstMinor; i <= lastMinor; ++i) {
            const bool major = i >= 0 && i % ticks_.minors == 0 && i / ticks_.minors < ticks_.majors;
            if (!major && ticks_.minors <= 1) continue;
            const float v = float(ticks_.first + i * minorStep);
            const float a = dash::gaugeAngle(geo_, dash::gaugeFraction(v, scale_));
            float x0, y0, x1, y1;
            dash::gaugePoint(geo_, a, r - 1, x0, y0);
            dash::gaugePoint(geo_, a, r - (major ? majorLen : minorLen), x1, y1);
            const float w = major ? majorW : minorW;
            s.drawWedgeLine(px(ox + x0), px(oy + y0), px(ox + x1), px(oy + y1), w, w,
                            major ? style_.unitColor : style_.labelColor);
        }
    }

    if (tickLabels_ && ticks_.majors > 0) {
        s.setFont(tickFont_);
        s.setTextSize(tickScale_);
        s.setTextColor(style_.unitColor);
        s.setTextDatum(lgfx::textdatum_t::middle_center);
        const float th = float(s.fontHeight());
        const float at = r - majorLen - th * 0.85f;
        for (int k = 0; k < ticks_.majors; ++k) {
            const double v = ticks_.first + k * ticks_.step;
            const float a = dash::gaugeAngle(geo_, dash::gaugeFraction(float(v), scale_));
            float x, y;
            dash::gaugePoint(geo_, a, at, x, y);
            s.drawString(dash::gaugeTickText(ticks_, v).c_str(), px(ox + x), px(oy + y));
        }
        if (ticks_.divisor == 1000) s.drawString("x1000", cx, px(oy + geo_.cy - r * 0.38f));
    }

    // The label, or an alert's text in the number's colour; a gauge without digits has
    // its unit beside it.
    const bool alertText = alertText_[0] != '\0';
    const char* label = alertText ? alertText_ : label_;
    if (label[0] == '\0') return;
    const bool withUnit = gaugeStyle_ == dash::WidgetStyle::Gauge && !alertText && unit_[0];
    s.setFont(style_.labelFont);
    s.setTextSize(labelScale_);
    const int16_t gap = withUnit ? int16_t(s.fontHeight() * 0.25f) : 0;
    const int16_t unitW = withUnit ? drawUnit(0, 0, 0, /*measureOnly=*/true) : 0;
    s.setFont(style_.labelFont);
    float scale = labelScale_;
    s.setTextSize(scale);
    int32_t tw = s.textWidth(label);
    const float room = float(geo_.label.w) * 0.96f - gap - unitW;
    if (tw > room && tw > 0) {  // a long alert text: smaller rather than cut off
        scale *= room / float(tw);
        s.setTextSize(scale);
        tw = s.textWidth(label);
    }
    const int16_t x0 = int16_t(ox + geo_.label.x + (geo_.label.w - (tw + gap + unitW)) / 2);
    const int16_t baseline = int16_t(oy + geo_.label.y + (geo_.label.h + s.fontHeight() * 0.72f) / 2);
    s.setTextColor(alertText ? style_.valueColor : style_.labelColor);
    s.setTextDatum(lgfx::textdatum_t::baseline_left);
    s.drawString(label, x0, baseline);
    if (withUnit) drawUnit(int16_t(x0 + tw + gap), baseline, style_.unitColor, /*measureOnly=*/false);
}

// Value and unit centred in a box, sharing a baseline (as the number style draws them).
void ValueWidget::drawDigits(lgfx::LGFX_Sprite& s, int16_t x, int16_t y, int16_t w, int16_t h, bool fresh) {
    s.setFont(style_.valueFont);
    s.setTextSize(valueScale_);
    const int16_t valueW = int16_t(s.textWidth(shown_));
    const int16_t fontH = int16_t(s.fontHeight());
    const int16_t gap = unit_[0] ? int16_t(fontH * 0.08f) : 0;
    const int16_t unitW = drawUnit(0, 0, 0, /*measureOnly=*/true);
    const int16_t x0 = int16_t(x + (w - (valueW + gap + unitW)) / 2);
    const int16_t baseline = int16_t(y + (h + fontH * 0.72f) / 2);
    s.setFont(style_.valueFont);
    s.setTextSize(valueScale_);
    s.setTextColor(fresh ? style_.valueColor : style_.staleColor);
    s.setTextDatum(lgfx::textdatum_t::baseline_left);
    s.drawString(shown_, x0, baseline);
    drawUnit(int16_t(x0 + valueW + gap), baseline, fresh ? style_.unitColor : style_.staleColor, /*measureOnly=*/false);
}

// What moves: the digits, the needle and its hub. Without a fresh value the needle rests
// at the start of the scale, dimmed. During an alert it takes the alert's colour.
void ValueWidget::drawNeedleAndDigits(lgfx::LGFX_Sprite& s, int16_t ox, int16_t oy) {
    if (gaugeStyle_ == dash::WidgetStyle::Both && !geo_.number.empty()) {
        drawDigits(s, int16_t(ox + geo_.number.x), int16_t(oy + geo_.number.y), geo_.number.w, geo_.number.h,
                   shownFresh_);
    }
    const bool fresh = shownNeedle_ >= 0;
    const uint16_t color = !fresh ? style_.staleColor
                                  : (style_.valueColor != baseValueColor_ ? style_.valueColor : needleColor_);
    const float r = geo_.r;
    const float a = dash::gaugeAngle(geo_, needleFraction(shownNeedle_));
    float tx, ty, bx, by;
    dash::gaugePoint(geo_, a, r * kNeedleLength, tx, ty);
    dash::gaugePoint(geo_, a + 180.0f, r * kNeedleTail, bx, by);
    const float w = std::max(1.5f, r * 0.03f);
    s.drawWedgeLine(px(ox + bx), px(oy + by), px(ox + tx), px(oy + ty), w, std::max(0.8f, w * 0.3f), color);
    const int32_t hub = std::max<int32_t>(3, px(r * kHub));
    const int32_t cx = px(ox + geo_.cx);
    const int32_t cy = px(oy + geo_.cy);
    s.fillSmoothCircle(cx, cy, hub, color);
    if (hub >= 6) s.fillSmoothCircle(cx, cy, hub / 3, style_.background);
}

// Pixels the needle at `position` covers (with its hub and antialiasing), in the widget.
Rect ValueWidget::needleBox(int16_t position) const {
    const float r = geo_.r;
    const float a = dash::gaugeAngle(geo_, needleFraction(position));
    float tx, ty, bx, by;
    dash::gaugePoint(geo_, a, r * kNeedleLength, tx, ty);
    dash::gaugePoint(geo_, a + 180.0f, r * kNeedleTail, bx, by);
    const float hub = std::max(3.0f, std::round(r * kHub)) + 2;
    const float pad = std::max(1.5f, r * 0.03f) + 3;
    const float x0 = std::min({tx - pad, bx - pad, geo_.cx - hub});
    const float y0 = std::min({ty - pad, by - pad, geo_.cy - hub});
    const float x1 = std::max({tx + pad, bx + pad, geo_.cx + hub});
    const float y1 = std::max({ty + pad, by + pad, geo_.cy + hub});
    const int16_t ix = int16_t(std::floor(x0)), iy = int16_t(std::floor(y0));
    return Rect{ix, iy, int16_t(std::ceil(x1) - ix), int16_t(std::ceil(y1) - iy)};
}

// Copies `r` (widget coordinates) from the dial's sprite into the widget's sprite. Both
// have the same size and rotation, so their buffers line up.
void ValueWidget::restoreFromDial(const Rect& r) {
    const uint8_t rotation = display_->rotation();
    const bool swap = rotation & 1;
    const int16_t bw = swap ? area_.h : area_.w;
    const int16_t bh = swap ? area_.w : area_.h;
    const Rect b = dash::rotateToPanel(r, rotation, bw, bh);
    auto* dst = static_cast<uint8_t*>(sprite_.getBuffer());
    const auto* src = static_cast<const uint8_t*>(dial_.getBuffer());
    if (dst == nullptr || src == nullptr || b.x < 0 || b.y < 0 || b.right() > bw || b.bottom() > bh) return;
    const size_t stride = size_t(bw) * 2;
    for (int16_t y = b.y; y < b.bottom(); ++y) {
        std::memcpy(dst + y * stride + size_t(b.x) * 2, src + y * stride + size_t(b.x) * 2, size_t(b.w) * 2);
    }
}

void ValueWidget::drawGauge(uint16_t canvasBackground) {
    lgfx::LGFX_Sprite& s = *target_;
    const bool cached = !shared_ && dial_.getBuffer() != nullptr;
    if (fullRedraw_ || !cached || !dialOk_) {
        if (cached) {
            if (!dialOk_) {
                dial_.fillSprite(style_.background);
                drawDial(dial_, 0, 0);
                dialOk_ = true;
            }
            std::memcpy(sprite_.getBuffer(), dial_.getBuffer(), size_t(area_.w) * area_.h * 2);
        } else if (!shared_) {
            s.fillSprite(style_.background);
            drawDial(s, 0, 0);
        } else {
            if (style_.background != canvasBackground) s.fillRect(ox_, oy_, area_.w, area_.h, style_.background);
            drawDial(s, ox_, oy_);
        }
        drawNeedleAndDigits(s, ox_, oy_);
        if (!shared_) display_->push(sprite_, area_);
    } else {
        // Only what moved: the needle where it was and where it is now, and the digits.
        Rect dirty;
        if (shownNeedle_ != drawnNeedle_) dirty = dash::unite(needleBox(drawnNeedle_), needleBox(shownNeedle_));
        const bool digits = std::strcmp(drawnText_, shown_) != 0 || drawnFresh_ != shownFresh_;
        if (digits && !geo_.number.empty()) dirty = dash::unite(dirty, geo_.number);
        // Even-aligned outwards (AMOLED windows), inside the widget.
        const int16_t x0 = int16_t(std::max(0, dirty.x & ~1));
        const int16_t y0 = int16_t(std::max(0, dirty.y & ~1));
        const int16_t x1 = int16_t(std::min<int>(area_.w, (dirty.right() + 1) & ~1));
        const int16_t y1 = int16_t(std::min<int>(area_.h, (dirty.bottom() + 1) & ~1));
        if (!dirty.empty() && x1 > x0 && y1 > y0) {
            const Rect part{x0, y0, int16_t(x1 - x0), int16_t(y1 - y0)};
            restoreFromDial(part);
            s.setClipRect(part.x, part.y, part.w, part.h);
            drawNeedleAndDigits(s, 0, 0);
            s.clearClipRect();
            display_->push(sprite_, area_, part);
        }
    }
    fullRedraw_ = false;
    drawnNeedle_ = shownNeedle_;
    strlcpy(drawnText_, shown_, sizeof drawnText_);
    drawnFresh_ = shownFresh_;
}
