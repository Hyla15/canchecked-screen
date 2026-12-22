#include "gradient.h"

#include <algorithm>
#include <cmath>

#include "alerts.h"
#include "gauge_design.h"
#include "units.h"
#include "text_util.h"

namespace dash {

namespace {

uint32_t tint(const GradientPoint& a, const GradientPoint& b, int step) {
    return mixColor(a.color, b.color, float(step) / kGradientSteps);
}

}  // namespace

const char* gradientOnName(GradientOn on) {
    switch (on) {
        case GradientOn::Number: return "number";
        case GradientOn::Meter: return "meter";
        case GradientOn::Both: break;
    }
    return "both";
}

bool gradientOnFromName(const char* name, GradientOn& out) { return enumFromName(name, gradientOnName, 0, 3, out); }

uint32_t ValueGradient::at(float value) const {
    if (points.empty() || !std::isfinite(value)) return kNoColor;
    if (value <= points.front().at) return points.front().color;
    for (size_t i = 1; i < points.size(); ++i) {
        const GradientPoint &a = points[i - 1], &b = points[i];
        if (value >= b.at) continue;
        const float t = (value - a.at) / (b.at - a.at);
        return tint(a, b, int(std::floor(t * kGradientSteps + 0.5f)));
    }
    return points.back().color;
}

void ValueGradient::colors(std::vector<uint32_t>& out) const {
    for (size_t i = 1; i < points.size(); ++i) {
        for (int step = 0; step <= kGradientSteps; ++step) out.push_back(tint(points[i - 1], points[i], step));
    }
}

ValueGradient ValueGradient::shown(const Conversion& to) const {
    ValueGradient out = *this;
    for (GradientPoint& p : out.points) p.at = float(to.apply(p.at));
    return out;
}

uint32_t visibleTint(uint32_t tint, uint32_t alertBehind, uint32_t face, uint8_t faceOpacity) {
    const uint32_t behind = alertBehind != kNoColor ? alertBehind : (faceOpacity >= 50 ? face : kNoColor);
    return tint == kNoColor || behind == kNoColor ? tint : readableOn(tint, behind);
}

void tidyGradient(ValueGradient& g) {
    std::vector<GradientPoint>& p = g.points;
    p.erase(std::remove_if(p.begin(), p.end(), [](const GradientPoint& x) { return !std::isfinite(x.at) || std::fabs(x.at) > 1e9f; }), p.end());
    if (p.size() > kMaxGradientPoints) p.resize(kMaxGradientPoints);
    std::stable_sort(p.begin(), p.end(), [](const GradientPoint& a, const GradientPoint& b) { return a.at < b.at; });
    p.erase(std::unique(p.begin(), p.end(), [](const GradientPoint& a, const GradientPoint& b) { return a.at == b.at; }), p.end());
    if (p.size() < kMinGradientPoints) p.clear();
    if (p.empty()) g.on = GradientOn::Both;
}

}  // namespace dash
