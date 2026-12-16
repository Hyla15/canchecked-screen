#include "shift_light.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "ms_time.h"

namespace dash {

namespace {

constexpr uint32_t kGreen = 0x00FF00;
constexpr uint32_t kOrange = 0xFF8C00;
constexpr uint32_t kRed = 0xFF0000;

constexpr double kPi = 3.14159265358979323846;
constexpr double kRoundPitchDeg = 8.0;  // between two dots on a round screen
constexpr int16_t kEdgeGap = 6;         // from the edge to a dot: 2 for the pixel shift, 4 to spare

int16_t dotRadius(int16_t size, double fraction) {
    const long r = std::lround(double(size) * fraction);
    return int16_t(std::max(4L, std::min(16L, r)));
}

}  // namespace

float shiftStepRpm(int shiftRpm, int step) {
    const float shift = float(shiftRpm);
    if (step > kShiftSteps) return shift;
    const float start = shift * kShiftStartFraction;
    return start + float(std::max(step, 1) - 1) * (shift - start) / float(kShiftSteps);
}

int shiftDotStep(int i) {
    const int middle = kShiftDots / 2;
    return kShiftSteps - std::abs(i - middle);
}

uint32_t shiftDotColor(int i) {
    const int step = shiftDotStep(i);
    if (step >= kShiftSteps) return kRed;
    return step > 3 ? kOrange : kGreen;
}

std::vector<ShiftDot> shiftLightDots(const Viewport& vp) {
    std::vector<ShiftDot> out(kShiftDots);
    const int middle = kShiftDots / 2;
    if (vp.round()) {
        const int16_t r = dotRadius(vp.radius(), 0.05);
        const double ring = double(vp.radius() - r - kEdgeGap);
        for (int i = 0; i < kShiftDots; ++i) {
            const double a = double(i - middle) * kRoundPitchDeg * kPi / 180.0;
            out[i].x = int16_t(vp.cx() + std::lround(ring * std::sin(a)));
            out[i].y = int16_t(vp.cy() - std::lround(ring * std::cos(a)));
            out[i].r = r;
        }
        return out;
    }
    const int16_t r = dotRadius(std::min(vp.width(), vp.height()), 0.025);
    const int pitch = int(std::lround(double(r) * 2.6));
    const int y = kEdgeGap + r;
    for (int i = 0; i < kShiftDots; ++i) {
        out[i].x = int16_t(vp.cx() + (i - middle) * pitch);
        out[i].y = int16_t(y);
        out[i].r = r;
    }
    return out;
}

void ShiftLight::configure(const ShiftLightConfig& cfg) {
    if (cfg != cfg_) level_ = 0;
    cfg_ = cfg;
}

int ShiftLight::levelAt(float rpm) const {
    int level = 0;
    while (level <= kShiftSteps && rpm >= shiftStepRpm(cfg_.rpm, level + 1)) ++level;
    return level;
}

void ShiftLight::update(const ValueReading& rpm, uint32_t nowMs) {
    const bool flashed = flashing();
    if (!cfg_.enabled || rpm.state != ValueState::Fresh || !std::isfinite(rpm.value)) {
        level_ = 0;
        return;
    }
    const float step = float(cfg_.rpm) * (1.0f - kShiftStartFraction) / float(kShiftSteps);
    const int up = levelAt(rpm.value);
    const int down = levelAt(rpm.value + step / 4.0f);
    if (up > level_) level_ = up;
    else if (down < level_) level_ = down;
    if (!flashed) flashSinceMs_ = nowMs;
    flashMs_ = msAge(nowMs, flashSinceMs_);
}

bool ShiftLight::lit(int i) const {
    if (flashing()) return (flashMs_ / kShiftFlashHalfPeriodMs) % 2 == 0;
    return shiftDotStep(i) <= level_;
}

}  // namespace dash
