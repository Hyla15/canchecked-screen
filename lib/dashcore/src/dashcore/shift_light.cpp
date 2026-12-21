#include "shift_light.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "ms_time.h"
#include "text_util.h"

namespace dash {

namespace {

constexpr uint32_t kGreen = 0x00FF00;
constexpr uint32_t kOrange = 0xFF8C00;
constexpr uint32_t kRed = 0xFF0000;

constexpr double kPi = 3.14159265358979323846;
constexpr int kEdgeGap = 6;  // from the edge to a dot: 2 for the pixel shift, 4 to spare

// How much of a round screen the lights take, in degrees.
double spanDegrees(ShiftShape s) {
    switch (s) {
        case ShiftShape::Half: return 180;
        case ShiftShape::Ring: return 360;
        case ShiftShape::Top: break;
    }
    return 88;
}

int dotRadius(const Viewport& vp) {
    const double size = vp.round() ? vp.radius() * 0.05 : std::min(vp.width(), vp.height()) * 0.025;
    return std::max(4, std::min(16, int(std::lround(size))));
}

int bandWidth(const Viewport& vp) { return int(std::lround(dotRadius(vp) * 1.5)); }

// A rectangular screen: from one light to the next along a line `inset` pixels from its edge.
double edgePitch(ShiftShape s, const Viewport& vp, int inset) {
    if (s == ShiftShape::Top) return double(std::lround(dotRadius(vp) * 2.6));
    const double half = vp.width() + vp.height() - 4 * inset;  // from the middle of the top to that of the bottom
    return (s == ShiftShape::Ring ? 2 * half : half) / shiftLightCount(s);
}

// The place `along` that line from the middle of the top, to the right (to the left when
// negative), from the middle of the screen's width and from its top.
void edgePlace(const Viewport& vp, int inset, double along, double& x, double& y) {
    const double width = vp.width() / 2.0 - inset, height = vp.height() - 2 * inset;
    const double way = std::fabs(along);
    if (way <= width) {
        x = way;
        y = inset;
    } else if (way <= width + height) {
        x = width;
        y = inset + way - width;
    } else {
        x = 2 * width + height - way;
        y = inset + height;
    }
    if (along < 0) x = -x;
}

// The dot of light `i`, counted from the middle one.
LightShape dotAt(int i, ShiftShape shape, const Viewport& vp) {
    const int r = dotRadius(vp), inset = kEdgeGap + r;
    double x, y;
    if (vp.round()) {
        const double a = i * spanDegrees(shape) / shiftLightCount(shape) * kPi / 180.0;
        const double ring = vp.radius() - inset;
        x = ring * std::sin(a);
        y = vp.cy() - double(std::lround(ring * std::cos(a)));
    } else {
        edgePlace(vp, inset, i * edgePitch(shape, vp, inset), x, y);
    }
    return LightShape::disc(int16_t(vp.cx() + std::lround(x)), int16_t(std::lround(y)), int16_t(r));
}

// Its piece of a solid band on a round screen.
LightShape arcAt(int i, ShiftShape shape, const Viewport& vp) {
    const double pitch = spanDegrees(shape) / shiftLightCount(shape);
    LightShape s;
    s.kind = LightShape::Kind::Arc;
    s.cx = vp.width() / 2.0f;
    s.cy = vp.height() / 2.0f;
    s.outer = vp.radius();
    s.inner = s.outer - float(bandWidth(vp));
    s.from = float((i - 0.5) * pitch);
    s.to = float((i + 0.5) * pitch);
    return s;
}

// And on a rectangular one: the part of the band from `from` to `to` pixels along the edge, from
// the middle of the top to the right, or to the left. A piece around a corner is two boxes.
void addBoxes(std::vector<ShiftLamp>& out, int light, const Viewport& vp, int from, int to, bool left) {
    const int w = vp.width(), h = vp.height(), half = vp.cx(), band = bandWidth(vp);
    const auto side = [&](int start, int length, auto box) {
        const int a = std::max(from - start, 0), b = std::min(to - start, length);
        if (b <= a) return;
        Rect r = box(a, b - a);
        if (left) r.x = int16_t(w - r.right());
        out.push_back(ShiftLamp{light, LightShape::filledBox(r)});
    };
    side(0, half, [&](int at, int n) { return Rect{int16_t(half + at), 0, int16_t(n), int16_t(band)}; });
    side(half, h, [&](int at, int n) { return Rect{int16_t(w - band), int16_t(at), int16_t(band), int16_t(n)}; });
    side(half + h, half, [&](int at, int n) { return Rect{int16_t(w - at - n), int16_t(h - band), int16_t(n), int16_t(band)}; });
}

}  // namespace

const char* shiftShapeName(ShiftShape s) {
    switch (s) {
        case ShiftShape::Half: return "half";
        case ShiftShape::Ring: return "ring";
        case ShiftShape::Top: break;
    }
    return "top";
}

bool shiftShapeFromName(const char* name, ShiftShape& out) {
    return enumFromName(name, shiftShapeName, 0, size_t(ShiftShape::Ring) + 1, out);
}

const char* shiftStyleName(ShiftStyle s) { return s == ShiftStyle::Solid ? "solid" : "dots"; }

bool shiftStyleFromName(const char* name, ShiftStyle& out) {
    return enumFromName(name, shiftStyleName, 0, size_t(ShiftStyle::Solid) + 1, out);
}

float shiftStepRpm(int shiftRpm, int step, int steps) {
    const float shift = float(shiftRpm);
    if (step > steps) return shift;
    const float start = shift * kShiftStartFraction;
    return start + float(std::max(step, 1) - 1) * (shift - start) / float(steps);
}

int shiftLightStep(int i, int count) { return (count + 1) / 2 - std::abs(i - count / 2); }

uint32_t shiftStepColor(int step, int steps) {
    const int before = step - 1;
    if (before * 2 < steps) return kGreen;
    return before * 6 < steps * 5 ? kOrange : kRed;
}

std::vector<ShiftLamp> shiftLamps(const ShiftLightConfig& cfg, const Viewport& vp) {
    const int count = shiftLightCount(cfg.shape), middle = count / 2;
    std::vector<ShiftLamp> out;
    out.reserve(size_t(count) + 4);
    for (int light = 0; light < count; ++light) {
        const int i = light - middle;
        if (cfg.style == ShiftStyle::Dots) {
            out.push_back(ShiftLamp{light, dotAt(i, cfg.shape, vp)});
        } else if (vp.round()) {
            out.push_back(ShiftLamp{light, arcAt(i, cfg.shape, vp)});
        } else {
            const double pitch = edgePitch(cfg.shape, vp, 0);
            const int from = int(std::lround(std::max(0.0, (std::abs(i) - 0.5) * pitch)));
            const int to = int(std::lround((std::abs(i) + 0.5) * pitch));
            if (i <= 0) addBoxes(out, light, vp, from, to, true);
            if (i >= 0) addBoxes(out, light, vp, from, to, false);
        }
    }
    return out;
}

void ShiftLight::configure(const ShiftLightConfig& cfg) {
    if (cfg != cfg_) level_ = 0;
    cfg_ = cfg;
}

int ShiftLight::levelAt(float rpm) const {
    int level = 0;
    while (level <= steps() && rpm >= shiftStepRpm(cfg_.rpm, level + 1, steps())) ++level;
    return level;
}

void ShiftLight::update(const ValueReading& rpm, uint32_t nowMs) {
    const bool flashed = flashing();
    if (!cfg_.enabled || rpm.state != ValueState::Fresh || !std::isfinite(rpm.value)) {
        level_ = 0;
        return;
    }
    const float room = float(cfg_.rpm) * (1.0f - kShiftStartFraction) / 24.0f;
    const int up = levelAt(rpm.value);
    const int down = levelAt(rpm.value + room);
    if (up > level_) level_ = up;
    else if (down < level_) level_ = down;
    if (!flashed) flashSinceMs_ = nowMs;
    flashMs_ = msAge(nowMs, flashSinceMs_);
}

bool ShiftLight::lit(int i) const {
    if (flashing()) return (flashMs_ / kShiftFlashHalfPeriodMs) % 2 == 0;
    return shiftLightStep(i, shiftLightCount(cfg_.shape)) <= level_;
}

}  // namespace dash
