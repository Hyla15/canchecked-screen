// ValueWidget as an analog gauge (style "gauge" or "both"); see value_widget.h. The
// geometry, ticks, zones and the shapes of the designs come from dashcore/gauge.h and
// gauge_design.h, which the host tests check.
//
// Classic is drawn by its own code, as it always was: with the default look it is the same
// to the pixel; its look only changes colours and options. The other designs draw the shapes
// of dash::dialShapes() and dash::valueShapes(), as the web page's previews do.

#include <algorithm>
#include <cmath>

#include "value_widget.h"

namespace {

using dash::GaugeDesign;
using dash::LookRole;

constexpr float kNeedleLength = 0.86f;  // tip, from the centre (x radius)
constexpr float kNeedleTail = 0.10f;    // behind the centre
constexpr float kHub = 0.075f;

int32_t px(float v) { return int32_t(std::lround(v)); }

constexpr float kSpotMax = 12.0f;  // discs at least this large are drawn with fillSmoothCircle

// The smallest rectangle around points, each with room around it.
class Box {
public:
    void add(float x, float y, float room) {
        x0_ = std::min(x0_, x - room);
        y0_ = std::min(y0_, y - room);
        x1_ = std::max(x1_, x + room);
        y1_ = std::max(y1_, y + room);
    }
    // Whole pixels; empty without points.
    Rect rect() const {
        if (x1_ <= x0_) return Rect{};
        const int16_t x = int16_t(std::floor(x0_)), y = int16_t(std::floor(y0_));
        return Rect{x, y, int16_t(std::ceil(x1_) - x), int16_t(std::ceil(y1_) - y)};
    }

private:
    float x0_ = 1e9f, y0_ = 1e9f, x1_ = -1e9f, y1_ = -1e9f;
};

// The pixels of a piece of a band around the middle of the gauge, with room for its edges.
Rect arcBox(const dash::GaugeGeometry& geo, float outer, float inner, float a0, float a1) {
    Box box;
    const auto add = [&](float a, float r) {
        float x, y;
        dash::gaugePoint(geo, a, r, x, y);
        box.add(x, y, 3);
    };
    for (const float r : {outer, inner}) {
        add(a0, r);
        add(a1, r);
    }
    for (float q = std::ceil(a0 / 90.0f) * 90.0f; q < a1; q += 90.0f) add(q, outer);
    return box.rect();
}

// A disc with soft edges, unless it lies outside the sprite's clip rectangle. That holds all of
// the disc or nothing of it: LovyanGFX's drawSpot ignores the rectangle, and clears it.
void spot(lgfx::LGFX_Sprite& s, int32_t cx, int32_t cy, float r, uint16_t c) {
    int32_t x, y, w, h;
    s.getClipRect(&x, &y, &w, &h);
    if (cx + r < x || cy + r < y || cx - r >= x + w || cy - r >= y + h) return;
    s.drawSpot(cx, cy, r, c);
    s.setClipRect(x, y, w, h);
}

uint16_t to565(uint32_t rgb) { return dash::toRgb565(rgb); }

float needleK(dash::GaugeThickness t) {
    return t == dash::GaugeThickness::Thin ? 0.6f : (t == dash::GaugeThickness::Thick ? 1.6f : 1.0f);
}

const lgfx::GFXfont* serifDigitsFont(int16_t h) {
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
    colors_ = shownColors_ = colors;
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
    drawnOnce_ = false;
    if (allocated_) computeFontScale();
}

void ValueWidget::setBehind(uint32_t color, const std::vector<uint32_t>& used) {
    if (!gauge_ || (look_.faceOpacity >= 100 && look_.trackOpacity >= 100)) return;
    dash::lookVeils(look_, colors_, dash::shareOf(look_.faceOpacity), face_, track_);
    shownColors_ = colors_;
    if (look_.faceOpacity >= 100) face_ = dash::PlateVeil{};
    std::vector<uint32_t> taken = used;
    for (const uint32_t c : colors_.c) {
        if (c != dash::kNoColor) taken.push_back(c);
    }
    inks_ = dash::chooseInks(background_, face_, track_, color, taken);
    inks_.faceVeil = face_.color != dash::kNoColor;
}

size_t ValueWidget::addLayer(dash::Compositor& screen, const dash::PixelBlock& pixels) {
    if (!inks_.faceVeil && !inks_.trackVeil) return screen.addLayer(pixels);
    const dash::Veil veils[dash::kVeils] = {dash::layerVeil(background_, inks_.face, face_), dash::layerVeil(background_, inks_.track, track_)};
    return screen.addLayer(pixels, veils);
}

uint16_t ValueWidget::lookColor(LookRole r) const {
    if (r == LookRole::Face && inks_.faceVeil) return inks_.face;
    const uint32_t c = shownColors_[r];
    return c == dash::kNoColor ? background_ : to565(c);
}

void ValueWidget::computeGaugeScale() {
    lgfx::LGFX_Sprite& s = sprite_;

    // The label (with the unit when there are no digits), as large as its row allows.
    s.setFont(style_.labelFont);
    s.setTextSize(1.0f);
    const float labelFontH = float(s.fontHeight());
    labelScale_ = labelFontH > 0 ? float(geo_.label.h) * 0.9f / labelFontH : 1.0f;
    s.setTextSize(labelScale_);
    float labelW = float(s.textWidth(label_));
    if (gaugeStyle_ == dash::WidgetStyle::Gauge && unit_[0]) {
        labelW += labelFontH * labelScale_ * 0.25f + float(unitWidth());
    }
    const float room = float(geo_.label.w) * 0.96f;
    if (labelW > room) labelScale_ *= room / labelW;
    if (labelScale_ < 0.4f) labelScale_ = 0.4f;

    // The digits (style Both): as large as the opening allows for the widest text.
    if (gaugeStyle_ == dash::WidgetStyle::Both) {
        const float unitW = float(unitWidth());
        s.setFont(style_.valueFont);
        s.setTextSize(1.0f);
        const float fontH = float(s.fontHeight());
        const float sampleW = float(s.textWidth(sample_));
        const float byHeight = fontH > 0 ? float(geo_.number.h) * 0.9f / fontH : 1.0f;
        const float byWidth = sampleW > 0 ? (float(geo_.number.w) * 0.96f - unitW) / sampleW : byHeight;
        valueScale_ = std::max(0.3f, std::min(byHeight, byWidth));
        valueScale_ = scaleFor(sample_, geo_.number.w);
    }

    // Tick numbers (Classic; the other designs size theirs per shape).
    const float tickH = std::max(8.0f, geo_.r * 0.1f);
    tickFont_ = tickH >= 22 ? &fonts::DejaVu24 : (tickH >= 14 ? &fonts::DejaVu18 : &fonts::DejaVu12);
    s.setFont(tickFont_);
    s.setTextSize(1.0f);
    const float fontH = float(s.fontHeight());
    tickScale_ = fontH > 0 ? tickH / fontH : 1.0f;
}

// Where on the scale a reading is, in needle positions; -1: nowhere (no fresh value, or no dial).
int16_t ValueWidget::scalePosition(const dash::ValueReading& reading) const {
    if (!gauge_ || reading.state != dash::ValueState::Fresh) return -1;
    return int16_t(std::lround(dash::gaugeFraction(reading.value, scale_) * needleSteps_));
}

float ValueWidget::needleFraction(int16_t position) const {
    return position < 0 ? 0.0f : float(position) / float(needleSteps_);
}

// The static part of Classic: zones, the edge of the scale, ticks with their numbers, and the
// label. The other designs: drawDesignDial().
void ValueWidget::drawDial(lgfx::LGFX_Sprite& s) {
    s.fillScreen(background_);
    if (look_.design != GaugeDesign::Classic) {
        drawDesignDial(s);
        return;
    }
    const float r = geo_.r;
    const int32_t cx = px(geo_.cx);
    const int32_t cy = px(geo_.cy);
    const float start = geo_.start;
    const float end = geo_.start + geo_.sweep;

    // A face, if the look gives it one (Classic has none by default).
    if (colors_[LookRole::Face] != dash::kNoColor) {
        const uint16_t face = lookColor(LookRole::Face);
        if (geo_.half) {
            const float bottom = geo_.cy + geo_.bottom * r - 1;
            s.fillArc(cx, cy, px(r), 0, 180, 360, face);
            s.fillRect(px(geo_.cx - r), cy, px(2 * r), px(bottom - geo_.cy), face);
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
            s.drawWedgeLine(px(x0), px(y0), px(x1), px(y1), w, w, major ? majorColor : minorColor);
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
            s.drawString(dash::gaugeTickText(ticks_, v).c_str(), px(x), px(y));
        }
        if (ticks_.divisor == 1000) s.drawString("x1000", cx, px(geo_.cy - r * 0.38f));
    }
    drawLabel(s);
}

// The static part of Sport, Ring, Segments and Vintage.
void ValueWidget::drawDesignDial(lgfx::LGFX_Sprite& s) {
    std::vector<dash::GaugeShape> shapes;
    dash::dialShapes(geo_, look_, shownColors_, scale_, zones_, shapes);
    for (const dash::GaugeShape& shape : shapes) drawShape(s, shape);
    drawLabel(s);
}

// The label, or an alert's text in the number's colour; a gauge without digits has its unit
// beside it.
void ValueWidget::drawLabel(lgfx::LGFX_Sprite& s) {
    const bool alertText = !alertText_.empty();
    const char* label = alertText ? alertText_.c_str() : label_;
    if (label[0] == '\0') return;
    const bool withUnit = gaugeStyle_ == dash::WidgetStyle::Gauge && !alertText && unit_[0];
    s.setFont(style_.labelFont);
    s.setTextSize(labelScale_);
    const int16_t gap = withUnit ? int16_t(s.fontHeight() * 0.25f) : 0;
    const int16_t unitW = withUnit ? unitWidth() : 0;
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
    const int16_t x0 = int16_t(geo_.label.x + (geo_.label.w - (tw + gap + unitW)) / 2);
    const int16_t baseline = int16_t(geo_.label.y + (geo_.label.h + s.fontHeight() * 0.72f) / 2);
    s.setTextColor(alertText ? style_.valueColor : lookColor(LookRole::Label));
    s.setTextDatum(lgfx::textdatum_t::baseline_left);
    s.drawString(label, x0, baseline);
    if (withUnit) drawOwnUnit(s, int16_t(x0 + tw + gap), baseline, lookColor(LookRole::Unit));
}

uint16_t ValueWidget::shapeColor(const dash::GaugeShape& s) const {
    if (s.veil == dash::GaugeShape::Veil::Face && inks_.faceVeil) return inks_.face;
    if (s.veil == dash::GaugeShape::Veil::Track && inks_.trackVeil) return inks_.track;
    return s.color == dash::kNoColor ? background_ : to565(s.color);
}

// One shape of dashcore's (widget coordinates).
void ValueWidget::drawShape(lgfx::LGFX_Sprite& s, const dash::GaugeShape& sh) {
    const uint16_t c = shapeColor(sh);
    switch (sh.kind) {
        case dash::GaugeShape::Kind::Arc: {
            if (sh.a1 - sh.a0 < 0.05f) break;
            {  // fillArc() goes through all of the rows that it may draw in
                int32_t x, y, w, h;
                s.getClipRect(&x, &y, &w, &h);
                const Rect in = dash::intersection(Rect{int16_t(x), int16_t(y), int16_t(w), int16_t(h)}, arcBox(geo_, sh.r0, sh.r1, sh.a0, sh.a1));
                if (!in.empty()) {
                    s.setClipRect(in.x, in.y, in.w, in.h);
                    s.fillArc(px(geo_.cx), px(geo_.cy), px(sh.r0), px(sh.r1), sh.a0, sh.a1, c);
                    s.setClipRect(x, y, w, h);
                }
            }
            const float half = (sh.r0 - sh.r1) / 2;
            const float mid = (sh.r0 + sh.r1) / 2;
            for (int end = 0; end < 2; ++end) {
                if (!(end == 0 ? sh.cap0 : sh.cap1)) continue;
                float x, y;
                dash::gaugePoint(geo_, end == 0 ? sh.a0 : sh.a1, mid, x, y);
                spot(s, px(x), px(y), half, c);
            }
            break;
        }
        case dash::GaugeShape::Kind::Disc: {
            const float r = sh.r;
            // A whole radius, or a large disc (a face; half a pixel does not show there):
            // drawSpot computes every pixel, about 150 ms for a face of a big gauge.
            if ((r >= 1 && std::fabs(r - std::round(r)) < 0.01f) || r >= kSpotMax) {
                s.fillSmoothCircle(px(sh.x), px(sh.y), px(r), c);
            } else {
                spot(s, px(sh.x), px(sh.y), r, c);
            }
            break;
        }
        case dash::GaugeShape::Kind::Line:
            s.drawWedgeLine(px(sh.x), px(sh.y), px(sh.x1), px(sh.y1), sh.t0, sh.t1, c);
            break;
        case dash::GaugeShape::Kind::Rect:
            s.fillRect(px(sh.x), px(sh.y), px(sh.w), px(sh.h), c);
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
            s.drawString(sh.text.c_str(), px(x), px(y));
            break;
        }
    }
}

void ValueWidget::designValueShapes(int16_t position, std::vector<dash::GaugeShape>& out) const {
    dash::ValueShapeColors vc;
    if (style_.valueColor != baseValueColor_) vc.alert = dash::toRgb888(style_.valueColor);
    else vc.alert = tints_.meter;
    vc.stale = dash::toRgb888(readable(style_.staleColor));
    vc.background = dash::toRgb888(background_);
    dash::valueShapes(geo_, look_, shownColors_, zones_, position >= 0, needleFraction(position), vc, out);
}

// The digits in the dial (style Both).
void ValueWidget::drawGaugeDigits() {
    drawDigits(placeDigits(geo_.number), !shownFresh_ ? readable(style_.staleColor) : numberColor(lookColor(LookRole::Digits)),
               shownFresh_ ? lookColor(LookRole::Unit) : readable(style_.staleColor));
}

// The needle and its hub (or the band, or the blocks). Without a fresh value the needle rests at
// the start of the scale, dimmed. During an alert it takes the alert's colour.
void ValueWidget::drawNeedle() {
    lgfx::LGFX_Sprite& s = sprite_;
    if (look_.design != GaugeDesign::Classic) {
        std::vector<dash::GaugeShape> shapes;
        designValueShapes(shownNeedle_, shapes);
        for (const dash::GaugeShape& shape : shapes) drawShape(s, shape);
        return;
    }
    const bool fresh = shownNeedle_ >= 0;
    const uint16_t color = !fresh ? readable(style_.staleColor) : meterColor(lookColor(LookRole::Needle));
    const float r = geo_.r;
    const float a = dash::gaugeAngle(geo_, needleFraction(shownNeedle_));
    float tx, ty, bx, by;
    dash::gaugePoint(geo_, a, r * kNeedleLength, tx, ty);
    dash::gaugePoint(geo_, a + 180.0f, r * kNeedleTail, bx, by);
    const float w = std::max(1.5f, r * 0.03f) * needleK(look_.needle);
    s.drawWedgeLine(px(bx), px(by), px(tx), px(ty), w, std::max(0.8f, w * 0.3f), color);
    const int32_t hub = std::max<int32_t>(3, px(r * kHub));
    const int32_t cx = px(geo_.cx);
    const int32_t cy = px(geo_.cy);
    s.fillSmoothCircle(cx, cy, hub, !fresh ? color : meterColor(lookColor(LookRole::Hub)));
    if (hub >= 6) s.fillSmoothCircle(cx, cy, hub / 3, lookColor(LookRole::Face));
}

// Adds the pixels that the needle at `position` covers (with its hub and antialiasing) to
// `parts`, in the widget: in short pieces, as a box around a slanted needle is mostly empty.
void ValueWidget::needleParts(int16_t position, std::vector<Rect>& parts) const {
    constexpr float kPieceLength = 40;
    const auto addLine = [&](float x0, float y0, float x1, float y1, float room) {
        const int n = std::max(1, int(std::ceil(std::hypot(x1 - x0, y1 - y0) / kPieceLength)));
        const float dx = (x1 - x0) / n, dy = (y1 - y0) / n;
        for (int i = 0; i < n; ++i) {
            Box box;
            box.add(x0 + dx * i, y0 + dy * i, room);
            box.add(x0 + dx * (i + 1), y0 + dy * (i + 1), room);
            parts.push_back(box.rect());
        }
    };
    const auto addDisc = [&](float x, float y, float room) {
        Box box;
        box.add(x, y, room);
        parts.push_back(box.rect());
    };
    if (look_.design != GaugeDesign::Classic) {
        std::vector<dash::GaugeShape> shapes;
        designValueShapes(position, shapes);
        for (const dash::GaugeShape& sh : shapes) {
            if (sh.kind == dash::GaugeShape::Kind::Line) {
                addLine(sh.x, sh.y, sh.x1, sh.y1, std::max(sh.t0, sh.t1) + 3);
            } else if (sh.kind == dash::GaugeShape::Kind::Disc) {
                addDisc(sh.x, sh.y, sh.r + 3);
            }
        }
        return;
    }
    const float r = geo_.r;
    const float a = dash::gaugeAngle(geo_, needleFraction(position));
    float tx, ty, bx, by;
    dash::gaugePoint(geo_, a, r * kNeedleLength, tx, ty);
    dash::gaugePoint(geo_, a + 180.0f, r * kNeedleTail, bx, by);
    addLine(bx, by, tx, ty, std::max(1.5f, r * 0.03f) * needleK(look_.needle) + 3);
    addDisc(geo_.cx, geo_.cy, std::max(3.0f, std::round(r * kHub)) + 2);
}

// The mark of the highest or lowest value.
std::vector<dash::GaugeShape> ValueWidget::markShapes(int16_t position) const {
    std::vector<dash::GaugeShape> shapes;
    if (position >= 0) {
        dash::peakShapes(geo_, look_, shownColors_, needleFraction(position), dash::toRgb888(background_), shapes);
    }
    return shapes;
}

void ValueWidget::drawMark() {
    for (const dash::GaugeShape& shape : markShapes(shownMark_)) drawShape(sprite_, shape);
}

// The pixels it covers, in the widget; empty without one.
Rect ValueWidget::markBox(int16_t position) const {
    Box box;
    for (const dash::GaugeShape& sh : markShapes(position)) {
        const float room = std::max(sh.t0, sh.t1) + 3;
        box.add(sh.x, sh.y, room);
        box.add(sh.x1, sh.y1, room);
    }
    return dash::intersection(box.rect(), Rect{0, 0, area_.w, area_.h});
}

// Ring and Segments: `r` with all of the band's round start, or with nothing of it (spot()).
Rect ValueWidget::withBandStart(const Rect& r) const {
    float outer, inner;
    dash::bandRadii(geo_, look_, outer, inner);
    Box start;
    float x, y;
    dash::gaugePoint(geo_, geo_.start, (outer + inner) / 2, x, y);
    start.add(x, y, (outer - inner) / 2 + 3);
    return dash::intersects(r, start.rect()) ? dash::unite(r, start.rect()) : r;
}

// Ring and Segments: the part of the band between two positions, with the round end.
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
    return withBandStart(arcBox(geo_, outer, inner, a0, a1));
}

// All of the band up to `to`, in short pieces, as a box around it is mostly empty.
void ValueWidget::bandParts(int16_t to, std::vector<Rect>& parts) const {
    constexpr float kPieceDegrees = 20;
    const int n = std::max(1, int(std::ceil((dash::gaugeAngle(geo_, needleFraction(to)) - geo_.start) / kPieceDegrees)));
    for (int i = 0; i < n; ++i) parts.push_back(bandBox(int16_t(int(to) * i / n), int16_t(int(to) * (i + 1) / n)));
}

// What to draw again since the last time. The needle goes over the digits and the peak's mark, and
// all of them over the clean dial, which has to come back under all of the needle or the mark:
// drawn over themselves, their soft edges would get harder every time. On a band the mark lies on
// top.
ValueWidget::GaugeChange ValueWidget::gaugeChange(bool everything) const {
    constexpr size_t kPartCost = 800;  // in pixels: beginning to draw again somewhere else
    const Rect all{0, 0, area_.w, area_.h};
    const Rect& n = geo_.number;
    const Rect digits = gaugeStyle_ == dash::WidgetStyle::Both && !n.empty()
                            ? Rect{int16_t(n.x - 4), int16_t(n.y - 4), int16_t(n.w + 8), int16_t(n.h + 8)}
                            : Rect{};
    const auto onDigits = [&](const Rect& r) { return dash::intersects(r, digits); };
    GaugeChange c;
    if (everything) {
        c.parts.push_back(all);
        c.needle = all;
        c.digits = !digits.empty();
        c.mark = true;
        return c;
    }
    const bool band = dash::designHasBand(look_.design);
    const bool tinted = tints_.meter != drawnTints_.meter;
    const bool moved = shownNeedle_ != drawnNeedle_ || tinted;
    const bool text = textChanged() && !digits.empty();
    const bool markMoved = shownMark_ != drawnMark_;
    const Rect mark = markBox(shownMark_), oldMark = markBox(drawnMark_);
    if (band) {
        if (tinted) {  // all of the band, with the mark over it
            bandParts(std::max({drawnNeedle_, shownNeedle_, int16_t(0)}), c.parts);
            for (const Rect& m : {mark, oldMark}) {
                if (!m.empty()) c.parts.push_back(m);
            }
            c.needle = all;
        } else if (moved || markMoved) {
            c.needle = bandBox(drawnNeedle_, shownNeedle_);
            if (markMoved || dash::intersects(c.needle, mark)) {  // with all of the mark, and the band up to it
                const auto ends = std::minmax({drawnNeedle_, shownNeedle_, drawnMark_, shownMark_});
                c.needle = withBandStart(dash::unite(bandBox(ends.first, ends.second), dash::unite(mark, oldMark)));
            }
            c.parts.push_back(c.needle);
        }
    } else {
        needleParts(shownNeedle_, c.parts);
        if (moved) {
            needleParts(drawnNeedle_, c.parts);
        } else if (!markMoved && !(text && (onDigits(mark) || std::any_of(c.parts.begin(), c.parts.end(), onDigits)))) {
            c.parts.clear();
        }
        if (!c.parts.empty()) c.needle = all;
        if (markMoved) {
            c.parts.push_back(mark);
            c.parts.push_back(oldMark);
        }
    }
    // Digits over themselves get harder edges too: all of them come back, or nothing.
    if (text || (band && tinted && std::any_of(c.parts.begin(), c.parts.end(), onDigits))) c.parts.push_back(digits);
    for (Rect& p : c.parts) p = dash::intersection(p, all);
    if (!band) {  // a larger part could have more of a band in it than `needle`
        dash::mergeRectsIf(c.parts, [](const Rect& a, const Rect& b) { return dash::betterTogether(a, b, kPartCost); });
    }
    const auto onMark = [&](const Rect& r) { return dash::intersects(r, mark); };
    c.mark = std::any_of(c.parts.begin(), c.parts.end(), onMark);
    if (c.mark) c.parts.push_back(mark);
    c.digits = std::any_of(c.parts.begin(), c.parts.end(), onDigits);
    return c;
}

void ValueWidget::drawGauge() {
    const bool cached = dial_.getBuffer() != nullptr;  // without memory for it: the dial again each time
    const GaugeChange c = gaugeChange(!drawnOnce_ || !cached);
    if (!cached) {
        drawDial(sprite_);
    } else {
        if (!dialOk_) drawDial(dial_);
        dialOk_ = true;
        const dash::PixelBlock to = display_->pixelsOf(sprite_, area_), from = display_->pixelsOf(dial_, area_);
        for (const Rect& p : c.parts) {
            dash::eachBand(screen_->help(), display_->toPanel(dash::offsetRect(p, area_.x, area_.y)),
                           [&](const Rect& band) { dash::copyPixels(to, from, band); });
        }
    }
    const bool band = dash::designHasBand(look_.design);
    if (c.mark && !band) drawMark();
    if (c.digits) drawGaugeDigits();
    if (!c.needle.empty()) {
        sprite_.setClipRect(c.needle.x, c.needle.y, c.needle.w, c.needle.h);
        drawNeedle();
        sprite_.clearClipRect();
    }
    if (c.mark && band) drawMark();
    for (const Rect& p : c.parts) drawn(p);
    drawnNeedle_ = shownNeedle_;
    drawnMark_ = shownMark_;
}
