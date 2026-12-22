#include "g_meter.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include "ms_time.h"
#include "plate_pen.h"

namespace dash {
namespace {

constexpr float kCircle = 60, kSmallCircle = 54;  // the outer one; smaller with the most of each direction around it
constexpr float kPast = 1.1f;                     // how far the ball goes, in outer circles
constexpr float kBall = 7, kHalfTrail = 1.5f;
constexpr float kCapital = 0.36f;                 // half the height of a digit, of the size of a text

float circleOf(const GMeterOptions& o) { return o.peaks ? kSmallCircle : kCircle; }

// A piece of the ball's way with a round corner at its start; `half` as wide.
void drawPiece(Pen& pen, const PlatePoint& from, const PlatePoint& to, float half, uint32_t color) {
    pen.line(pen.x(from.x), pen.y(from.y), pen.x(to.x), pen.y(to.y), half, half, color);
    pen.moveTo(from.x, from.y);
    pen.disc(half, color);
    pen.moveTo(0, 0);
}

void drawBall(Pen& pen, const PlatePoint& at, uint32_t color) {
    pen.moveTo(at.x, at.y);
    pen.disc(kBall, color);
}

}  // namespace

PlatePoint ballPlace(const GMeterOptions& o, float lateral, float longitudinal) {
    const float r = circleOf(o), to = (o.flip ? 1 : -1) * r / o.range;
    PlatePoint p{lateral * to, -longitudinal * to};
    const float far = std::hypot(p.x, p.y), most = r * kPast;
    if (far > most) {
        p.x *= most / far;
        p.y *= most / far;
    }
    return p;
}

BallSides ballSides(const GMeterOptions& o) {
    if (o.flip) return {MotionPeaks::Forward, MotionPeaks::Right, MotionPeaks::Back, MotionPeaks::Left};
    return {MotionPeaks::Back, MotionPeaks::Left, MotionPeaks::Forward, MotionPeaks::Right};
}

GMeterTexts gMeterTexts(const GaugeGeometry& g, const GMeterOptions& o) {
    const float unit = g.r / kPlateEdge;
    const auto at = [&](float x, float baseline, float size, float room, LookRole color) {
        GaugeText t;
        t.what = GaugeText::What::Number;
        t.x = g.cx + x * unit;
        t.baseline = g.cy + baseline * unit;
        t.size = size * unit;
        t.room = room * unit;
        t.color = color;
        return t;
    };
    GMeterTexts t;
    t.total = at(o.peaks ? 31 : 34, o.peaks ? 37 : 40, 14, 46, LookRole::Digits);
    // In the middle of what is left of the plate around the outer circle.
    constexpr float kAt = (kSmallCircle + 77) / 2, kSize = 9.5f, kRoom = 21;
    t.up = at(0, -kAt + kCapital * kSize, kSize, kRoom, LookRole::Label);
    t.right = at(kAt, kCapital * kSize, kSize, kRoom, LookRole::Label);
    t.down = at(0, kAt + kCapital * kSize, kSize, kRoom, LookRole::Label);
    t.left = at(-kAt, kCapital * kSize, kSize, kRoom, LookRole::Label);
    return t;
}

void gMeterDial(const GaugeGeometry& g, const LookColors& c, const GMeterOptions& o, std::vector<GaugeShape>& out) {
    out.clear();
    Pen pen(g, out);
    pen.plate(c);
    const float r = circleOf(o);
    const uint32_t lines = c[LookRole::Minor];
    pen.line(pen.x(-r), pen.y(0), pen.x(r), pen.y(0), 0.5f, 0.5f, lines);
    pen.line(pen.x(0), pen.y(-r), pen.x(0), pen.y(r), 0.5f, 0.5f, lines);
    pen.arc(r / 2 + 0.5f, r / 2 - 0.5f, r / 2 - 0.5f, 0, 360, lines);
    pen.arc(r + 0.5f, r - 0.5f, r - 0.5f, 0, 360, c[LookRole::Major]);
}

void gMeterBall(const GaugeGeometry& g, const LookColors& c, const std::vector<PlatePoint>& way, std::vector<GaugeShape>& out) {
    out.clear();
    if (way.empty()) return;
    Pen pen(g, out);
    for (size_t i = 0; i + 1 < way.size(); ++i) drawPiece(pen, way[i], way[i + 1], kHalfTrail, c[LookRole::Fill]);
    drawBall(pen, way.back(), c[LookRole::Needle]);
}

bool GMeter::configure(int16_t w, int16_t h, const GaugeLook& look, const Theme& theme, const GMeterOptions& options, const ValueDisplay& total) {
    look_ = look;
    options_ = options;
    total_ = total;
    colors_ = shownColors_ = lookColors(look, theme);
    geo_ = gaugeGeometry(w, h, WidgetStyle::Both, look.design, GaugeArc::Auto);
    fresh_ = false;
    count_ = 0;
    PlateVeil track;
    lookVeils(look_, shownColors_, shareOf(look_.faceOpacity), face_, track);
    return geo_.valid();
}

void GMeter::usedColors(std::vector<uint32_t>& out) const {
    for (const uint32_t c : colors_.c) {
        if (c != kNoColor) out.push_back(c);
    }
    out.push_back(kStaleColor);
}

bool GMeter::update(const Reading& now, const Behind& behind, uint32_t nowMs) {
    const bool had = fresh_;
    fresh_ = now.lateral.state == ValueState::Fresh && now.longitudinal.state == ValueState::Fresh &&
             std::isfinite(now.lateral.value) && std::isfinite(now.longitudinal.value);
    if (fresh_) {
        // In steps of half a pixel, and only when it is worth it: the last bits of the sensor always move.
        const float unit = geo_.r / kPlateEdge;
        const PlatePoint to = ballPlace(options_, now.lateral.value, now.longitudinal.value);
        if (!had || std::hypot(to.x - ball_.x, to.y - ball_.y) * unit > 0.6f) {
            const auto step = [&](float v) { return std::round(v * unit * 2) / (2 * unit); };
            ball_ = {step(to.x), step(to.y)};
        }
        const uint32_t every = uint32_t(options_.trail) * 1000 / kPieces;
        if (!had) count_ = 0;
        if (options_.trail > 0 && (count_ == 0 || msElapsed(nowMs, steppedMs_, every))) {
            // By the clock, whatever the pace of the updates; not after a pause.
            steppedMs_ = count_ == 0 || msElapsed(nowMs, steppedMs_, 2 * every) ? nowMs : steppedMs_ + every;
            last_ = (last_ + 1) % kPieces;
            way_[last_] = ball_;
            count_ = std::min(count_ + 1, kPieces);
        }
    }
    number_ = valueText(now.total.number, total_.decimals);
    for (size_t i = 0; i < MotionPeaks::Sides; ++i) {
        ValueReading r;
        r.state = ValueState::Fresh;
        r.value = now.peaks != nullptr ? now.peaks->of(MotionPeaks::Side(i)) : 0;
        peaks_[i] = r.value > 0 ? valueText(r, total_.decimals) : "";
    }

    const LookColors before = shownColors_;
    const PlateVeil faceBefore = face_;
    behind_ = behind;
    alert_ = now.total.alert;
    const uint32_t fill = alert_.active ? alert_[AlertStyle::Background] : kNoColor;
    onFace_ = colors_[LookRole::Face] != kNoColor && !behind.covered && fill == kNoColor;
    alertBehind_ = valueColors(alert_, colors_[LookRole::Digits], behind, onFace_).alertBehind;
    PlateVeil track;
    lookOver(look_, colors_, behind, fill, shownColors_, face_, track);
    return face_.color != faceBefore.color || !std::equal(std::begin(before.c), std::end(before.c), std::begin(shownColors_.c));
}

void GMeter::dial(std::vector<GaugeShape>& out) const { gMeterDial(geo_, shownColors_, options_, out); }

void GMeter::moving(std::vector<GaugeShape>& out) const {
    out.clear();
    if (!fresh_) return;
    // By their place in the ring, so that a piece stays the same shape until it goes: that is what is
    // compared to find what has changed. The newest goes to the ball.
    Pen pen(geo_, out);
    for (size_t i = 0; i < kPieces && options_.trail > 0; ++i) {
        const size_t age = (last_ + kPieces - i) % kPieces;
        const bool there = age < count_;
        const PlatePoint from = there ? way_[i] : PlatePoint{}, to = !there ? from : (age == 0 ? ball_ : way_[(i + 1) % kPieces]);
        drawPiece(pen, from, to, there ? kHalfTrail : 0, shownColors_[LookRole::Fill]);
    }
    drawBall(pen, ball_, shownColors_[LookRole::Needle]);
}

void GMeter::texts(TextPainter& painter, std::vector<PlacedText>& out) const {
    out.clear();
    const GMeterTexts at = gMeterTexts(geo_, options_);
    const auto readable = [&](uint32_t color) { return alertBehind_ == kNoColor ? color : readableOn(color, alertBehind_); };
    const auto add = [&](const GaugeText& place, const std::string& text, const std::string& unit, const std::string& widest, uint32_t color) {
        out.push_back(placeText(painter, place, text, unit, widest));
        out.back().color = out.back().unitColor = toRgb565(color);
    };
    const bool fresh = number_ != "--";
    const uint32_t number = fresh ? valueColors(alert_, colors_[LookRole::Digits], behind_, onFace_).number : readable(kStaleColor);
    add(at.total, number_, total_.unit, total_.sample, number);
    if (!options_.peaks) return;
    const BallSides sides = ballSides(options_);
    const uint32_t label = readable(colors_[LookRole::Label]);
    add(at.up, peaks_[sides.up], "", "8.88", label);
    add(at.right, peaks_[sides.right], "", "8.88", label);
    add(at.down, peaks_[sides.down], "", "8.88", label);
    add(at.left, peaks_[sides.left], "", "8.88", label);
}

}  // namespace dash
