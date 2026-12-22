#include "graph.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "plate_pen.h"

namespace dash {
namespace {

constexpr float kEdge = 6;             // of a rectangular plate, around what is on it
constexpr float kNumber = 24, kLabel = 12;
constexpr uint32_t kColumnMs = 66;     // a column takes two updates of the screen, or more

int16_t whole(float v) { return int16_t(std::lround(v)); }

GaugeText text(float x, float baseline, float size, float room, LookRole color, GaugeText::What what) {
    GaugeText t;
    t.what = what;
    t.x = x;
    t.baseline = baseline;
    t.size = size;
    t.room = room;
    t.color = color;
    return t;
}

}  // namespace

GraphPlace graphPlace(int16_t w, int16_t h, const GraphOptions& o, const GaugeLook& look) {
    GraphPlace p;
    float left, right, top, bottom, unit;
    using What = GaugeText::What;
    if (o.wide) {
        if (w < GraphOptions::kMinWideW || h < GraphOptions::kMinWideH) return p;
        unit = std::min(float(w) / 150, float(h) / 100);
        p.halfW = float(w) / 2;
        p.halfH = float(h) / 2;
        p.plate.cx = p.halfW;
        p.plate.cy = p.halfH;
        p.plate.r = unit * kPlateEdge;
        const float edge = kEdge * unit, room = float(w) / 2 - 2 * edge;
        left = edge;
        right = float(w) - edge;
        top = 32 * unit;
        bottom = float(h) - edge;
        // Above it, each in its half.
        p.label = text(edge + room / 2, 21 * unit, kLabel * unit, room, LookRole::Label, What::Label);
        p.number = text(float(w) - edge - room / 2, 25 * unit, kNumber * unit, room, LookRole::Digits, What::Number);
    } else {
        p.plate = gaugeGeometry(w, h, WidgetStyle::Both, GaugeDesign::Graph, GaugeArc::Auto);
        if (!p.plate.valid()) return p;
        unit = p.plate.r / kPlateEdge;
        left = p.plate.cx - 67 * unit;
        right = p.plate.cx + 67 * unit;
        top = p.plate.cy - 24 * unit;
        bottom = p.plate.cy + 34 * unit;
        p.number = text(p.plate.cx, p.plate.cy - 34 * unit, kNumber * unit, 92, LookRole::Digits, What::Number);
        p.number.room *= unit;
        p.label = text(p.plate.cx, p.plate.cy + 52 * unit, kLabel * unit, 86 * unit, LookRole::Label, What::Label);
    }
    const int width = int(right - left);
    p.columnPx = int16_t(std::max(2, int(std::ceil(float(width) * float(kColumnMs) / (float(o.seconds) * 1000)))));
    p.columns = size_t(width / p.columnPx);
    const int16_t plotW = int16_t(p.columns * size_t(p.columnPx));
    const int16_t x = whole((left + right) / 2 - float(plotW) / 2), y = whole(top);
    p.plot = Rect{x, y, plotW, int16_t(whole(bottom) - y)};
    p.half = std::max(0.75f, (look.band == GaugeThickness::Thin ? 1.0f : (look.band == GaugeThickness::Thick ? 2.5f : 1.5f)) * unit);
    return p;
}

void graphDial(const GraphPlace& p, const LookColors& c, std::vector<GaugeShape>& out) {
    out.clear();
    Pen pen(p.plate, out);
    if (p.halfW <= 0) return pen.plate(c);
    const float unit = p.plate.r / kPlateEdge, w = 2 * p.halfW, h = 2 * p.halfH;
    if (c[LookRole::Face] != kNoColor) {
        pen.line(0, p.halfH, w, p.halfH, p.halfH / unit, p.halfH / unit, c[LookRole::Face]);
        pen.veil(GaugeShape::Veil::Face);
    }
    if (c[LookRole::Rim] == kNoColor) return;
    const float half = std::max(1.0f, std::round(unit));  // whole pixels: an even thickness
    const float in = half / unit;
    pen.line(0, half, w, half, in, in, c[LookRole::Rim]);
    pen.line(0, h - half, w, h - half, in, in, c[LookRole::Rim]);
    pen.line(half, 2 * half, half, h - 2 * half, in, in, c[LookRole::Rim]);
    pen.line(w - half, 2 * half, w - half, h - 2 * half, in, in, c[LookRole::Rim]);
}

void graphHelp(const GraphPlace& p, const LookColors& c, float fraction, std::vector<GaugeShape>& out) {
    out.clear();
    if (!std::isfinite(fraction) || fraction < -0.001f || fraction > 1.001f) return;  // off the scale
    Pen pen(p.plate, out);
    const float dash = pen.px(4), y = float(p.plot.bottom()) - fraction * float(p.plot.h);
    const float half = std::max(0.5f, pen.px(0.5f)) / pen.px(1), end = float(p.plot.right());
    for (float x = float(p.plot.x); x < end; x += 2 * dash) pen.line(x, y, std::min(end, x + dash), y, half, half, c[LookRole::Major]);
}

bool Graph::configure(const GraphPlace& place, const GaugeLook& look, const Theme& theme, const GraphOptions& options,
                      const ValueDisplay& display, const ValueGradient& gradient, GraphLine::Edge* memory) {
    if (!place.valid() || memory == nullptr) return false;
    place_ = place;
    look_ = look;
    options_ = options;
    display_ = display;
    gradient_ = gradient;
    colors_ = shownColors_ = lookColors(look, theme);
    PlateVeil track;
    lookVeils(look_, shownColors_, shareOf(look_.faceOpacity), face_, track);
    line_.configure(place_.plot, place_.columnPx, place_.half, memory);
    drawn_ = false;
    help_ = NAN;
    scale_ = GaugeScale{0, 0};
    return true;
}

void Graph::usedColors(std::vector<uint32_t>& out) const {
    for (const uint32_t c : colors_.c) {
        if (c != kNoColor) out.push_back(c);
    }
    out.push_back(kStaleColor);
}

// The scale: its own, or around what there is and the line to compare with. True when it is another.
bool Graph::setScale(const GraphLog& log, bool moved) {
    const GaugeScale before = scale_;
    const bool ownMin = std::isfinite(options_.min), ownMax = std::isfinite(options_.max);
    if (!ownMin || !ownMax) {
        if (!moved && before.max > before.min && !(help_ < before.min) && !(help_ > before.max)) return false;
        float low, high;
        const bool any = log.range(low, high);
        if (any) {
            low = display_.number(low);
            high = display_.number(high);
            if (std::isfinite(help_)) {
                low = std::min(low, help_);
                high = std::max(high, help_);
            }
        } else if (std::isfinite(help_)) {
            low = high = help_;
        } else {
            low = high = (display_.scale.min + display_.scale.max) / 2;
        }
        const float least = (display_.scale.max - display_.scale.min) / 10;
        scale_ = before.max > before.min ? keepGraphScale(before, low, high, least) : graphScale(low, high, least);
    }
    if (ownMin) scale_.min = display_.number(options_.min);
    if (ownMax) scale_.max = display_.number(options_.max);
    if (!(scale_.max > scale_.min)) scale_.max = scale_.min + 1;
    return scale_.min != before.min || scale_.max != before.max;
}

bool Graph::update(const Reading& now, const GraphLog& log, const Behind& behind) {
    now_ = now.value;
    float help = NAN;
    if (std::isfinite(options_.helpAt)) help = display_.number(options_.helpAt);
    else if (now.help.state == ValueState::Fresh && std::isfinite(now.help.value)) help = display_.number(now.help.value);
    help_ = help;
    const bool moved = !drawn_ || moves_ != log.moves();
    if (setScale(log, moved) || moved) {
        // From a value in its own unit to a part of the height, in one go.
        const float zero = display_.number(0), one = display_.number(1);
        const float high = scale_.max - scale_.min;
        line_.set(log, (one - zero) / high, (zero - scale_.min) / high);
        moves_ = log.moves();
        drawn_ = true;
    }

    const LookColors before = shownColors_;
    const PlateVeil faceBefore = face_;
    behind_ = behind;
    const uint32_t fill = now_.alert.active ? now_.alert[AlertStyle::Background] : kNoColor;
    onFace_ = colors_[LookRole::Face] != kNoColor && !behind.covered && fill == kNoColor;
    PlateVeil track;
    lookOver(look_, colors_, behind, fill, shownColors_, face_, track);
    line_.setColor(toRgb565(shownColors_[LookRole::Fill]));
    return face_.color != faceBefore.color || !std::equal(std::begin(before.c), std::end(before.c), std::begin(shownColors_.c));
}

void Graph::moving(std::vector<GaugeShape>& out) const {
    // In half pixels: the last bits of a value always move.
    const float steps = 2 * float(place_.plot.h);
    const float at = (help_ - scale_.min) / (scale_.max - scale_.min);
    graphHelp(place_, shownColors_, std::round(at * steps) / steps, out);
}

void Graph::texts(TextPainter& painter, std::vector<PlacedText>& out) const {
    out.clear();
    const bool fresh = now_.number.state == ValueState::Fresh;
    const uint32_t digits = colors_[LookRole::Digits];
    const uint32_t alertBehind = valueColors(now_.alert, digits, behind_, onFace_).alertBehind;
    const auto readable = [&](uint32_t color) { return alertBehind == kNoColor ? color : readableOn(color, alertBehind); };
    const uint32_t tint = fresh ? visibleTint(gradient_.forNumber(now_.number.value), alertBehind, colors_[LookRole::Face], look_.faceOpacity) : kNoColor;
    const auto add = [&](const GaugeText& at, const std::string& text, const std::string& unit, const std::string& widest, uint32_t color) {
        out.push_back(placeText(painter, at, text, unit, widest));
        out.back().color = out.back().unitColor = toRgb565(color);
    };
    const bool beside = unitBesideNumber(display_.unit);
    add(place_.number, valueText(now_.number, display_.decimals), beside ? display_.unit : "", display_.sample,
        fresh ? valueColors(now_.alert, tint != kNoColor ? tint : digits, behind_, onFace_).number : readable(kStaleColor));
    if (now_.alert.active && now_.alert.text != nullptr) {
        return add(place_.label, now_.alert.text, "", now_.alert.text, valueColors(now_.alert, digits, behind_, onFace_).number);
    }
    const std::string label = (beside ? display_.label : labelWithUnit(display_)) + ", " + std::to_string(options_.seconds) + " s";
    add(place_.label, label, "", label, readable(colors_[LookRole::Label]));
}

}  // namespace dash
