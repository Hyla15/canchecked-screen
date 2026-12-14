// ValueWidget as an analog gauge (style "gauge" or "both"); see value_widget.h. The
// geometry, ticks, zones and the shapes of the designs come from dashcore/gauge.h and
// gauge_design.h, which the host tests check.
//
// Classic is drawn by its own code, as it always was: with the default look it is the same
// to the pixel; its look only changes colours and options. The other designs draw the shapes
// of dash::dialShapes() and dash::valueShapes(), as the web page's previews do.

#include <algorithm>
#include <cmath>
#include <cstring>

#include "value_widget.h"

namespace {

using dash::GaugeDesign;
using dash::LookRole;

constexpr float kNeedleLength = 0.86f;  // tip, from the centre (x radius)
constexpr float kNeedleTail = 0.10f;    // behind the centre
constexpr float kHub = 0.075f;

int32_t px(float v) { return int32_t(std::lround(v)); }

constexpr float kSpotMax = 12.0f;  // discs at least this large are drawn with fillSmoothCircle

bool outsideClip(lgfx::LGFX_Sprite& s, int32_t x, int32_t y, int32_t w, int32_t h) {
    return ValueWidget::clipMisses(s, x, y, w, h);
}

// Text centred on (x, y) with the sprite's font and size, unless it lies outside the clip.
void centredText(lgfx::LGFX_Sprite& s, const char* text, int32_t x, int32_t y) {
    const int32_t w = s.textWidth(text) + 4;
    const int32_t h = s.fontHeight() + 4;
    if (outsideClip(s, x - w / 2, y - h / 2, w, h)) return;
    s.drawString(text, x, y);
}

// LovyanGFX's drawWedgeLine and drawSpot end by clearing the clip rectangle. These keep the
// caller's: a needle redrawn in its strip, the dial redrawn over a changed piece of the
// background, overlapping items drawn only where something changed. Without them the rest is
// drawn again outside the strip (slow, and antialiased edges darken with every redraw).
void wedge(lgfx::LGFX_Sprite& s, int32_t x0, int32_t y0, int32_t x1, int32_t y1, float r0, float r1, uint16_t c) {
    int32_t x, y, w, h;
    s.getClipRect(&x, &y, &w, &h);
    s.drawWedgeLine(x0, y0, x1, y1, r0, r1, c);
    s.setClipRect(x, y, w, h);
}

void spot(lgfx::LGFX_Sprite& s, int32_t cx, int32_t cy, float r, uint16_t c) {
    int32_t x, y, w, h;
    s.getClipRect(&x, &y, &w, &h);
    s.drawSpot(cx, cy, r, c);
    s.setClipRect(x, y, w, h);
}

uint16_t to565(uint32_t rgb) { return dash::toRgb565(rgb); }

// RGB565 to 0xRRGGBB, so that to565() gives the same colour back.
uint32_t to888(uint16_t c) {
    const uint32_t r = c >> 11, g = (c >> 5) & 0x3F, b = c & 0x1F;
    return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}

float needleK(dash::GaugeThickness t) {
    return t == dash::GaugeThickness::Thin ? 0.6f : (t == dash::GaugeThickness::Thick ? 1.6f : 1.0f);
}

const lgfx::IFont* digitsFont(int16_t h) {
    return h >= 110 ? &fonts::DejaVu72 : (h >= 70 ? &fonts::DejaVu56 : &fonts::DejaVu40);
}

const lgfx::IFont* serifDigitsFont(int16_t h) {
    return h >= 70 ? &fonts::FreeSerifBold24pt7b : (h >= 40 ? &fonts::FreeSerifBold18pt7b : &fonts::FreeSerifBold12pt7b);
}

// The font for scale numbers and other small text of a design, about `h` pixels high.
const lgfx::IFont* shapeFont(dash::GaugeFont f, float h) {
    switch (f) {
        case dash::GaugeFont::SansBold:
            return h >= 30 ? &fonts::FreeSansBold18pt7b : (h >= 20 ? &fonts::FreeSansBold12pt7b : &fonts::FreeSansBold9pt7b);
        case dash::GaugeFont::Serif:
            return h >= 30 ? &fonts::FreeSerifBold18pt7b : (h >= 20 ? &fonts::FreeSerifBold12pt7b : &fonts::FreeSerifBold9pt7b);
        case dash::GaugeFont::Sans: break;
    }
    return h >= 22 ? &fonts::DejaVu24 : (h >= 14 ? &fonts::DejaVu18 : &fonts::DejaVu12);
}

}  // namespace

void ValueWidget::setGauge(dash::WidgetStyle style, const dash::GaugeScale& scale,
                           const std::vector<dash::GaugeZone>& zones, const dash::GaugeLook& look,
                           const dash::LookColors& colors) {
    gaugeStyle_ = style;
    scale_ = scale;
    zones_ = zones;
    look_ = look;
    colors_ = colors;
    gauge_ = false;
    if (dash::hasDial(style)) {
        geo_ = dash::gaugeGeometry(area_.w, area_.h, style, look.design, look.arc);
        gauge_ = geo_.valid();
    }
    if (gauge_) {
        ticks_ = dash::gaugeTicks(scale_, dash::gaugeMaxIntervals(geo_.r));
        tickLabels_ = dash::gaugeTickLabels(geo_.r);
        const bool vintage = look.design == GaugeDesign::Vintage;
        if (look.design == GaugeDesign::Segments) {
            needleSteps_ = int16_t(dash::segmentCount(geo_, look_));  // one position per block
        } else {
            // About one position per pixel the tip (or the end of the band) travels.
            const float travel = geo_.sweep * 3.14159265f / 180.0f * geo_.r * kNeedleLength;
            needleSteps_ = int16_t(std::max(32.0f, std::min(2000.0f, travel)));
        }
        if (style == dash::WidgetStyle::Both) {
            style_.valueFont = vintage ? serifDigitsFont(geo_.number.h) : digitsFont(geo_.number.h);
        }
        if (vintage) {
            style_.labelFont = geo_.label.h >= 34 ? &fonts::FreeSerif12pt7b : &fonts::FreeSerif9pt7b;
        } else {
            style_.labelFont = geo_.label.h >= 34 ? &fonts::DejaVu24 : &fonts::DejaVu18;
        }
        bar_ = false;
    }
    baseValueColor_ = style_.valueColor;
    dialOk_ = false;
    fullRedraw_ = true;
    drawnOnce_ = false;
    if (allocated_) computeFontScale();
}

uint16_t ValueWidget::lookColor(LookRole r) const {
    const uint32_t c = colors_[r];
    return c == dash::kNoColor ? style_.background : to565(c);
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

    // Tick numbers (Classic; the other designs size theirs per shape).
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

// The static part of Classic: zones, the edge of the scale, ticks with their numbers, and the
// label. The other designs: drawDesignDial().
void ValueWidget::drawDial(lgfx::LGFX_Sprite& s, int16_t ox, int16_t oy) {
    if (look_.design != GaugeDesign::Classic) {
        drawDesignDial(s, ox, oy);
        return;
    }
    const float r = geo_.r;
    const int32_t cx = px(ox + geo_.cx);
    const int32_t cy = px(oy + geo_.cy);
    const float start = geo_.start;
    const float end = geo_.start + geo_.sweep;

    // A face, if the look gives it one (Classic has none by default).
    if (colors_[LookRole::Face] != dash::kNoColor) {
        const uint16_t face = lookColor(LookRole::Face);
        if (geo_.half) {
            const float bottom = geo_.cy + geo_.bottom * r - 1;
            s.fillArc(cx, cy, px(r), 0, 180, 360, face);
            s.fillRect(px(ox + geo_.cx - r), cy, px(2 * r), px(bottom - geo_.cy), face);
        } else {
            s.fillSmoothCircle(cx, cy, px(r), face);
        }
    }

    // Zones along the outer edge, under the ticks.
    for (const dash::GaugeZone& z : zones_) {
        s.fillArc(cx, cy, px(r), px(r * 0.9f), dash::gaugeAngle(geo_, z.from), dash::gaugeAngle(geo_, z.to),
                  to565(z.color));
    }
    const int32_t edge = std::max<int32_t>(2, px(r * 0.018f));
    s.fillArc(cx, cy, px(r), px(r) - edge, start, end, lookColor(LookRole::Rim));

    const float majorLen = r * 0.13f;
    if (ticks_.majors > 0) {
        const float minorLen = r * 0.065f;
        const float majorW = std::max(1.0f, r * 0.012f);
        const float minorW = std::max(0.6f, r * 0.006f);
        const uint16_t majorColor = lookColor(LookRole::Major);
        const uint16_t minorColor = lookColor(LookRole::Minor);
        const double minorStep = ticks_.step / ticks_.minors;
        const int firstMinor = int(std::ceil((scale_.min - ticks_.first) / minorStep - 1e-4));
        const int lastMinor = int(std::floor((scale_.max - ticks_.first) / minorStep + 1e-4));
        for (int i = firstMinor; i <= lastMinor; ++i) {
            const bool major = i >= 0 && i % ticks_.minors == 0 && i / ticks_.minors < ticks_.majors;
            if (!major && (ticks_.minors <= 1 || !look_.minorTicks)) continue;
            const float v = float(ticks_.first + i * minorStep);
            const float a = dash::gaugeAngle(geo_, dash::gaugeFraction(v, scale_));
            float x0, y0, x1, y1;
            dash::gaugePoint(geo_, a, r - 1, x0, y0);
            dash::gaugePoint(geo_, a, r - (major ? majorLen : minorLen), x1, y1);
            const float w = major ? majorW : minorW;
            wedge(s, px(ox + x0), px(oy + y0), px(ox + x1), px(oy + y1), w, w, major ? majorColor : minorColor);
        }
    }

    if (look_.scaleNumbers && tickLabels_ && ticks_.majors > 0) {
        s.setFont(tickFont_);
        s.setTextSize(tickScale_);
        s.setTextColor(lookColor(LookRole::Numbers));
        s.setTextDatum(lgfx::textdatum_t::middle_center);
        const float th = float(s.fontHeight());
        const float at = r - majorLen - th * 0.85f;
        for (int k = 0; k < ticks_.majors; ++k) {
            const double v = ticks_.first + k * ticks_.step;
            const float a = dash::gaugeAngle(geo_, dash::gaugeFraction(float(v), scale_));
            float x, y;
            dash::gaugePoint(geo_, a, at, x, y);
            centredText(s, dash::gaugeTickText(ticks_, v).c_str(), px(ox + x), px(oy + y));
        }
        if (ticks_.divisor == 1000) centredText(s, "x1000", cx, px(oy + geo_.cy - r * 0.38f));
    }
    drawLabel(s, ox, oy);
}

// The static part of Sport, Ring, Segments and Vintage.
void ValueWidget::drawDesignDial(lgfx::LGFX_Sprite& s, int16_t ox, int16_t oy) {
    std::vector<dash::GaugeShape> shapes;
    dash::dialShapes(geo_, look_, colors_, scale_, zones_, shapes);
    for (const dash::GaugeShape& shape : shapes) drawShape(s, ox, oy, shape);
    drawLabel(s, ox, oy);
}

// The label, or an alert's text in the number's colour; a gauge without digits has its unit
// beside it.
void ValueWidget::drawLabel(lgfx::LGFX_Sprite& s, int16_t ox, int16_t oy) {
    const bool alertText = alertText_[0] != '\0';
    const char* label = alertText ? alertText_ : label_;
    if (label[0] == '\0') return;
    if (outsideClip(s, ox + geo_.label.x - 4, oy + geo_.label.y - 4, geo_.label.w + 8, geo_.label.h + 8)) return;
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
    s.setTextColor(alertText ? style_.valueColor : lookColor(LookRole::Label));
    s.setTextDatum(lgfx::textdatum_t::baseline_left);
    s.drawString(label, x0, baseline);
    if (withUnit) drawUnit(int16_t(x0 + tw + gap), baseline, lookColor(LookRole::Unit), /*measureOnly=*/false);
}

// One shape of dashcore's (widget coordinates, moved by ox, oy).
void ValueWidget::drawShape(lgfx::LGFX_Sprite& s, int16_t ox, int16_t oy, const dash::GaugeShape& sh) {
    const uint16_t c = sh.color == dash::kNoColor ? style_.background : to565(sh.color);
    switch (sh.kind) {
        case dash::GaugeShape::Kind::Arc: {
            if (sh.a1 - sh.a0 < 0.05f) break;
            s.fillArc(px(ox + geo_.cx), px(oy + geo_.cy), px(sh.r0), px(sh.r1), sh.a0, sh.a1, c);
            const float half = (sh.r0 - sh.r1) / 2;
            const float mid = (sh.r0 + sh.r1) / 2;
            for (int end = 0; end < 2; ++end) {
                if (!(end == 0 ? sh.cap0 : sh.cap1)) continue;
                float x, y;
                dash::gaugePoint(geo_, end == 0 ? sh.a0 : sh.a1, mid, x, y);
                spot(s, px(ox + x), px(oy + y), half, c);
            }
            break;
        }
        case dash::GaugeShape::Kind::Disc: {
            const float r = sh.r;
            // A whole radius, or a large disc (a face; half a pixel does not show there):
            // drawSpot computes every pixel, about 150 ms for a face of a big gauge.
            if ((r >= 1 && std::fabs(r - std::round(r)) < 0.01f) || r >= kSpotMax) {
                s.fillSmoothCircle(px(ox + sh.x), px(oy + sh.y), px(r), c);
            } else {
                spot(s, px(ox + sh.x), px(oy + sh.y), r, c);
            }
            break;
        }
        case dash::GaugeShape::Kind::Line:
            wedge(s, px(ox + sh.x), px(oy + sh.y), px(ox + sh.x1), px(oy + sh.y1), sh.t0, sh.t1, c);
            break;
        case dash::GaugeShape::Kind::Rect:
            s.fillRect(px(ox + sh.x), px(oy + sh.y), px(sh.w), px(sh.h), c);
            break;
        case dash::GaugeShape::Kind::Num:
        case dash::GaugeShape::Kind::Text: {
            s.setFont(shapeFont(sh.font, sh.size));
            s.setTextSize(1.0f);
            const float fh = float(s.fontHeight());
            s.setTextSize(fh > 0 ? sh.size / fh : 1.0f);
            s.setTextColor(c);
            s.setTextDatum(lgfx::textdatum_t::middle_center);
            float x = sh.x, y = sh.y;
            if (sh.kind == dash::GaugeShape::Kind::Num) {
                dash::gaugePoint(geo_, sh.a, sh.rIn - float(s.fontHeight()) * 0.85f, x, y);
            }
            centredText(s, sh.text.c_str(), px(ox + x), px(oy + y));
            break;
        }
    }
}

// Value and unit centred in a box, sharing a baseline (as the number style draws them).
void ValueWidget::drawDigits(lgfx::LGFX_Sprite& s, int16_t x, int16_t y, int16_t w, int16_t h, bool fresh) {
    const bool alert = style_.valueColor != baseValueColor_;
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
    s.setTextColor(!fresh ? style_.staleColor : (alert ? style_.valueColor : lookColor(LookRole::Digits)));
    s.setTextDatum(lgfx::textdatum_t::baseline_left);
    s.drawString(shown_, x0, baseline);
    drawUnit(int16_t(x0 + valueW + gap), baseline, fresh ? lookColor(LookRole::Unit) : style_.staleColor,
             /*measureOnly=*/false);
}

void ValueWidget::designValueShapes(int16_t position, std::vector<dash::GaugeShape>& out) const {
    dash::ValueShapeColors vc;
    if (style_.valueColor != baseValueColor_) vc.alert = to888(style_.valueColor);
    vc.stale = to888(style_.staleColor);
    vc.background = to888(style_.background);
    dash::valueShapes(geo_, look_, colors_, zones_, position >= 0, needleFraction(position), vc, out);
}

// What moves: the digits, and the needle and its hub (or the band, or the blocks). Without a
// fresh value the needle rests at the start of the scale, dimmed. During an alert it takes
// the alert's colour.
void ValueWidget::drawNeedleAndDigits(lgfx::LGFX_Sprite& s, int16_t ox, int16_t oy) {
    if (gaugeStyle_ == dash::WidgetStyle::Both && !geo_.number.empty() &&
        !outsideClip(s, ox + geo_.number.x - 4, oy + geo_.number.y - 4, geo_.number.w + 8, geo_.number.h + 8)) {
        drawDigits(s, int16_t(ox + geo_.number.x), int16_t(oy + geo_.number.y), geo_.number.w, geo_.number.h,
                   shownFresh_);
    }
    if (look_.design != GaugeDesign::Classic) {
        std::vector<dash::GaugeShape> shapes;
        designValueShapes(shownNeedle_, shapes);
        for (const dash::GaugeShape& shape : shapes) drawShape(s, ox, oy, shape);
        return;
    }
    const bool fresh = shownNeedle_ >= 0;
    const bool alert = style_.valueColor != baseValueColor_;
    const uint16_t color = !fresh ? style_.staleColor : (alert ? style_.valueColor : lookColor(LookRole::Needle));
    const float r = geo_.r;
    const float a = dash::gaugeAngle(geo_, needleFraction(shownNeedle_));
    float tx, ty, bx, by;
    dash::gaugePoint(geo_, a, r * kNeedleLength, tx, ty);
    dash::gaugePoint(geo_, a + 180.0f, r * kNeedleTail, bx, by);
    const float w = std::max(1.5f, r * 0.03f) * needleK(look_.needle);
    wedge(s, px(ox + bx), px(oy + by), px(ox + tx), px(oy + ty), w, std::max(0.8f, w * 0.3f), color);
    const int32_t hub = std::max<int32_t>(3, px(r * kHub));
    const int32_t cx = px(ox + geo_.cx);
    const int32_t cy = px(oy + geo_.cy);
    s.fillSmoothCircle(cx, cy, hub, !fresh || alert ? color : lookColor(LookRole::Hub));
    if (hub >= 6) s.fillSmoothCircle(cx, cy, hub / 3, lookColor(LookRole::Face));
}

namespace {

Rect boxOf(float x0, float y0, float x1, float y1) {
    const int16_t ix = int16_t(std::floor(x0)), iy = int16_t(std::floor(y0));
    return Rect{ix, iy, int16_t(std::ceil(x1) - ix), int16_t(std::ceil(y1) - iy)};
}

}  // namespace

// Pixels the needle at `position` covers (with its hub and antialiasing), in the widget.
Rect ValueWidget::needleBox(int16_t position) const {
    if (look_.design != GaugeDesign::Classic) {
        std::vector<dash::GaugeShape> shapes;
        designValueShapes(position, shapes);
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (const dash::GaugeShape& sh : shapes) {
            if (sh.kind == dash::GaugeShape::Kind::Line) {
                const float pad = std::max(sh.t0, sh.t1) + 3;
                x0 = std::min({x0, sh.x - pad, sh.x1 - pad});
                y0 = std::min({y0, sh.y - pad, sh.y1 - pad});
                x1 = std::max({x1, sh.x + pad, sh.x1 + pad});
                y1 = std::max({y1, sh.y + pad, sh.y1 + pad});
            } else if (sh.kind == dash::GaugeShape::Kind::Disc) {
                const float pad = sh.r + 3;
                x0 = std::min(x0, sh.x - pad);
                y0 = std::min(y0, sh.y - pad);
                x1 = std::max(x1, sh.x + pad);
                y1 = std::max(y1, sh.y + pad);
            }
        }
        return x1 > x0 ? boxOf(x0, y0, x1, y1) : Rect{};
    }
    const float r = geo_.r;
    const float a = dash::gaugeAngle(geo_, needleFraction(position));
    float tx, ty, bx, by;
    dash::gaugePoint(geo_, a, r * kNeedleLength, tx, ty);
    dash::gaugePoint(geo_, a + 180.0f, r * kNeedleTail, bx, by);
    const float hub = std::max(3.0f, std::round(r * kHub)) + 2;
    const float pad = std::max(1.5f, r * 0.03f) * needleK(look_.needle) + 3;
    return boxOf(std::min({tx - pad, bx - pad, geo_.cx - hub}), std::min({ty - pad, by - pad, geo_.cy - hub}),
                 std::max({tx + pad, bx + pad, geo_.cx + hub}), std::max({ty + pad, by + pad, geo_.cy + hub}));
}

// Ring and Segments: the part of the band between two positions (with the round end).
Rect ValueWidget::bandBox(int16_t from, int16_t to) const {
    float outer, inner;
    dash::bandRadii(geo_, look_, outer, inner);
    const float f0 = needleFraction(std::min(from, to));
    const float f1 = needleFraction(std::max(from, to));
    float a0, a1;
    if (look_.design == GaugeDesign::Segments) {
        const int n = dash::segmentCount(geo_, look_);
        const int lo = dash::segmentsLit(f0, n);
        const int hi = std::max(lo + 1, dash::segmentsLit(f1, n));
        float b0, b1;
        dash::segmentAngles(geo_, n, std::min(lo, n - 1), a0, b0);
        dash::segmentAngles(geo_, n, std::min(hi - 1, n - 1), b1, a1);
    } else {
        const float cap = (outer - inner) / 2 / std::max(1.0f, (outer + inner) / 2) * 180.0f / 3.14159265f;
        a0 = dash::gaugeAngle(geo_, f0) - cap - 1;
        a1 = dash::gaugeAngle(geo_, f1) + cap + 1;
    }
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    auto add = [&](float a, float r) {
        float x, y;
        dash::gaugePoint(geo_, a, r, x, y);
        x0 = std::min(x0, x);
        y0 = std::min(y0, y);
        x1 = std::max(x1, x);
        y1 = std::max(y1, y);
    };
    for (float r : {outer, inner}) {
        add(a0, r);
        add(a1, r);
    }
    for (float q = std::ceil(a0 / 90.0f) * 90.0f; q < a1; q += 90.0f) add(q, outer);
    return boxOf(x0 - 3, y0 - 3, x1 + 3, y1 + 3);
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

// What moved since the gauge was drawn: the needle where it was and where it is now (or the
// band between them), and the digits; widget coordinates, even-aligned outwards (AMOLED
// windows), inside the widget. Empty: nothing.
Rect ValueWidget::movedPart() const {
    Rect dirty;
    if (shownNeedle_ != drawnNeedle_) {
        dirty = dash::designHasBand(look_.design) ? bandBox(drawnNeedle_, shownNeedle_)
                                            : dash::unite(needleBox(drawnNeedle_), needleBox(shownNeedle_));
    }
    const bool digits = std::strcmp(drawnText_, shown_) != 0 || drawnFresh_ != shownFresh_;
    if (digits && !geo_.number.empty()) dirty = dash::unite(dirty, geo_.number);
    if (dirty.empty()) return Rect{};
    const int16_t x0 = int16_t(std::max(0, dirty.x & ~1));
    const int16_t y0 = int16_t(std::max(0, dirty.y & ~1));
    const int16_t x1 = int16_t(std::min<int>(area_.w, (dirty.right() + 1) & ~1));
    const int16_t y1 = int16_t(std::min<int>(area_.h, (dirty.bottom() + 1) & ~1));
    return x1 > x0 && y1 > y0 ? Rect{x0, y0, int16_t(x1 - x0), int16_t(y1 - y0)} : Rect{};
}

Rect ValueWidget::changedArea() const {
    const Rect all = drawnArea();
    if (!gauge_ || fullRedraw_) return all;
    const Rect part = movedPart();
    if (part.empty()) return all;  // something else changed (the bar of a number)
    return Rect{int16_t(all.x + part.x), int16_t(all.y + part.y), part.w, part.h};
}

void ValueWidget::drawGauge(const Fill& canvas, bool push) {
    lgfx::LGFX_Sprite& s = *target_;
    const bool cached = !shared_ && dial_.getBuffer() != nullptr;
    if (fullRedraw_ || !cached || !dialOk_) {
        if (cached) {
            if (!dialOk_) {
                fill_.paint(dial_, area_, area_);
                drawDial(dial_, 0, 0);
                dialOk_ = true;
            }
            std::memcpy(sprite_.getBuffer(), dial_.getBuffer(), size_t(area_.w) * area_.h * 2);
        } else if (!shared_) {
            fill_.paint(s, area_, area_);
            drawDial(s, 0, 0);
        } else if (!dialKept_) {
            if (fill_ != canvas) fill_.paint(s, canvasArea_, drawnArea());
            drawDial(s, ox_, oy_);
        }  // otherwise the group has put the dial in the canvas already
        drawNeedleAndDigits(s, ox_, oy_);
        if (!shared_ && push) display_->push(sprite_, area_);
    } else {
        // Only what moved.
        const Rect part = movedPart();
        if (!part.empty()) {
            restoreFromDial(part);
            s.setClipRect(part.x, part.y, part.w, part.h);
            drawNeedleAndDigits(s, 0, 0);
            s.clearClipRect();
            if (push) display_->push(sprite_, area_, part);
        }
    }
    fullRedraw_ = false;
    drawnNeedle_ = shownNeedle_;
    strlcpy(drawnText_, shown_, sizeof drawnText_);
    drawnFresh_ = shownFresh_;
}

void ValueWidget::drawDialInto(lgfx::LGFX_Sprite& s, const Fill& canvas) {
    if (!allocated_ || !dialKept_) return;
    if (fill_ != canvas) fill_.paint(s, canvasArea_, drawnArea());  // an alert's background
    drawDial(s, ox_, oy_);
    dialOk_ = true;
}

void ValueWidget::redrawBackground(const Rect& part) {
    if (!allocated_ || shared_) return;
    if (!drawnOnce_ || fullRedraw_) {
        draw(fill_, /*push=*/false);  // all of it: the sprite is not up to date anyway
        return;
    }
    const int x0 = std::max<int>(part.x, area_.x) - area_.x, y0 = std::max<int>(part.y, area_.y) - area_.y;
    const int x1 = std::min<int>(part.right(), area_.right()) - area_.x;
    const int y1 = std::min<int>(part.bottom(), area_.bottom()) - area_.y;
    if (x1 <= x0 || y1 <= y0) return;
    const Rect rel{int16_t(x0), int16_t(y0), int16_t(x1 - x0), int16_t(y1 - y0)};
    const bool cached = gauge_ && dial_.getBuffer() != nullptr && dialOk_;
    if (!cached) {
        // Everything there again (a number, or a gauge without room for its dial).
        sprite_.setClipRect(rel.x, rel.y, rel.w, rel.h);
        draw(fill_, /*push=*/false);
        sprite_.clearClipRect();
        return;
    }
    // The dial there again over the new background, then what moves on top of it.
    fill_.paint(dial_, area_, Rect{int16_t(area_.x + x0), int16_t(area_.y + y0), rel.w, rel.h});
    dial_.setClipRect(rel.x, rel.y, rel.w, rel.h);
    drawDial(dial_, 0, 0);
    dial_.clearClipRect();
    restoreFromDial(rel);
    sprite_.setClipRect(rel.x, rel.y, rel.w, rel.h);
    drawNeedleAndDigits(sprite_, 0, 0);
    sprite_.clearClipRect();
}
