#include "gauge.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace dash {
namespace {

struct DefaultScale {
    Channel channel;
    float min;
    float max;
};

// What a dial shows by default (web/js/model/gauge.js has the same table).
const DefaultScale kDefaultScales[] = {
    {Channel::Rpm, 0.0f, 8000.0f},
    {Channel::Tps, 0.0f, 100.0f},
    {Channel::Map, 0.0f, 200.0f},
    {Channel::Clt, 40.0f, 120.0f},
    {Channel::Iat, 0.0f, 80.0f},
    {Channel::Afr, 10.0f, 20.0f},
    {Channel::Lambda, 0.7f, 1.3f},
    {Channel::AfrTarget, 10.0f, 20.0f},
    {Channel::LambdaTarget, 0.7f, 1.3f},
    {Channel::Batt, 10.0f, 16.0f},
    {Channel::IgnAdv, -10.0f, 50.0f},
    {Channel::OilPress, 0.0f, 700.0f},
    {Channel::OilTemp, 40.0f, 160.0f},
    {Channel::FuelPress, 0.0f, 600.0f},
    {Channel::Egt1, 0.0f, 1000.0f},
    {Channel::Gear, 0.0f, 6.0f},
    {Channel::Speed, 0.0f, 200.0f},
};

constexpr float kPi = 3.14159265f;
constexpr float kPad = 2.0f;         // pixels kept free at the widget's edges
constexpr float kOpenBelow = 0.74f;  // 270° dial: its drawing reaches this far below the centre (x r)

// 180° dial: room under the centre line for the text (x r).
float roomBelow(WidgetStyle style) { return style == WidgetStyle::Both ? 0.66f : 0.36f; }

Rect box(float cx, float y0, float y1, float halfW) {
    const int16_t x = int16_t(std::lround(cx - halfW));
    const int16_t y = int16_t(std::lround(y0));
    return Rect{x, y, int16_t(std::lround(cx + halfW) - x), int16_t(std::lround(y1) - y)};
}

int decimalsOf(double x) {
    for (int d = 0; d <= 3; ++d) {
        const double y = x * std::pow(10.0, d);
        if (std::fabs(y - std::round(y)) < 1e-6 * std::fmax(1.0, std::fabs(y))) return d;
    }
    return 3;
}

// Scales come from floats (1.3f is 1.29999995), so tick counts allow for a little slack.
constexpr double kTol = 1e-4;

bool divides(double range, double step) {
    const double n = range / step;
    return std::fabs(n - std::round(n)) < kTol;
}

}  // namespace

bool defaultGaugeScale(Channel ch, GaugeScale& out) {
    for (const DefaultScale& d : kDefaultScales) {
        if (d.channel == ch) {
            out.min = d.min;
            out.max = d.max;
            return true;
        }
    }
    return false;
}

GaugeScale defaultGaugeScale(const CatalogEntry& e) {
    GaugeScale s;
    if (e.source.kind == ValueSource::Kind::Channel && defaultGaugeScale(e.source.channel, s)) return s;
    if (e.hasRange && e.rangeMin < e.rangeMax) {
        s.min = e.rangeMin;
        s.max = e.rangeMax;
    }
    return s;
}

GaugeScale gaugeScaleFor(const CatalogEntry& e, const ScreenValue* overrides) {
    const GaugeScale def = defaultGaugeScale(e);
    if (overrides == nullptr) return def;
    GaugeScale s = def;
    if (overrides->hasGaugeMin) s.min = overrides->gaugeMin;
    if (overrides->hasGaugeMax) s.max = overrides->gaugeMax;
    return s.min < s.max ? s : def;
}

GaugeGeometry gaugeGeometry(int16_t w, int16_t h, WidgetStyle style) {
    GaugeGeometry g;
    const float width = float(w) - 2 * kPad;
    const float height = float(h) - 2 * kPad;
    if (width <= 0 || height <= 0) return g;
    const float below = roomBelow(style);
    const float r270 = std::fmin(width / 2, height / (1 + kOpenBelow));
    const float r180 = std::fmin(width / 2, height / (1 + below));
    g.cx = float(w) / 2;
    if (r180 <= r270 * 1.08f) {
        g.r = std::floor(r270);
        g.start = 135;
        g.sweep = 270;
        g.cy = height >= 2 * g.r ? float(h) / 2 : kPad + (height - (1 + kOpenBelow) * g.r) / 2 + g.r;
        const float r = g.r;
        if (style == WidgetStyle::Both) {
            g.number = box(g.cx, g.cy + 0.12f * r, g.cy + 0.46f * r, 0.46f * r);
            g.label = box(g.cx, g.cy + 0.50f * r, g.cy + 0.70f * r, 0.40f * r);
        } else {
            g.label = box(g.cx, g.cy + 0.22f * r, g.cy + 0.50f * r, 0.42f * r);
        }
    } else {
        g.r = std::floor(r180);
        g.start = 180;
        g.sweep = 180;
        g.cy = kPad + (height - (1 + below) * g.r) / 2 + g.r;
        const float r = g.r;
        if (style == WidgetStyle::Both) {
            g.number = box(g.cx, g.cy + 0.10f * r, g.cy + 0.46f * r, 0.90f * r);
            g.label = box(g.cx, g.cy + 0.46f * r, g.cy + 0.66f * r, 0.80f * r);
        } else {
            g.label = box(g.cx, g.cy + 0.08f * r, g.cy + 0.36f * r, 0.80f * r);
        }
    }
    return g;
}

float gaugeFraction(float value, const GaugeScale& scale) {
    if (!(scale.max > scale.min) || !std::isfinite(value)) return 0.0f;
    const float f = (value - scale.min) / (scale.max - scale.min);
    return f < 0 ? 0.0f : (f > 1 ? 1.0f : f);
}

float gaugeAngle(const GaugeGeometry& g, float fraction) { return g.start + g.sweep * fraction; }

void gaugePoint(const GaugeGeometry& g, float angle, float radius, float& x, float& y) {
    const float a = angle * kPi / 180.0f;
    x = g.cx + radius * std::cos(a);
    y = g.cy + radius * std::sin(a);
}

int gaugeMaxIntervals(float r) { return r >= 150 ? 10 : (r >= 80 ? 8 : (r >= 45 ? 6 : 4)); }

bool gaugeTickLabels(float r) { return r >= 50; }

GaugeTicks gaugeTicks(const GaugeScale& scale, int maxIntervals) {
    GaugeTicks t;
    const double lo = scale.min, hi = scale.max, range = hi - lo;
    if (!(range > 0) || maxIntervals < 1) return t;
    static const double kMantissas[] = {1, 2, 2.5, 5};
    const double base = std::pow(10.0, std::floor(std::log10(range / maxIntervals)));
    // Candidate steps from small to large: the first that fits, unless one of the next few
    // divides the scale evenly (0-150 in steps of 25 rather than 20).
    double first = 0, even = 0;
    int firstMant = 0, evenMant = 0, fitting = 0;
    for (int i = 0; i < 12 && fitting < 4; ++i) {
        const int m = i % 4;
        const double step = kMantissas[m] * base * std::pow(10.0, i / 4);
        const double n = range / step;
        if (n > maxIntervals + kTol) continue;
        if (n < 2 - kTol) break;
        ++fitting;
        if (first == 0) {
            first = step;
            firstMant = m;
        }
        if (divides(range, step) && divides(lo, step)) {
            even = step;
            evenMant = m;
            break;
        }
    }
    if (first == 0) {
        // Not even two intervals of a round step: the ends only.
        t.first = lo;
        t.step = range;
        t.majors = 2;
        t.decimals = std::max(decimalsOf(lo), decimalsOf(hi));
        return t;
    }
    t.step = even != 0 ? even : first;
    const int mant = even != 0 ? evenMant : firstMant;
    t.first = std::ceil(lo / t.step - kTol) * t.step;
    t.majors = int(std::floor((hi - t.first) / t.step + kTol)) + 1;
    t.minors = mant == 1 ? 4 : 5;  // 2 in quarters; 1, 2.5 and 5 in fifths
    const double big = std::fmax(std::fabs(lo), std::fabs(hi));
    if (big >= 2000 && divides(t.step, 100)) t.divisor = 1000;
    t.decimals = std::max(decimalsOf(t.step / t.divisor), decimalsOf(t.first / t.divisor));
    return t;
}

std::string gaugeTickText(const GaugeTicks& t, double value) {
    double v = value / t.divisor;
    const double half = 0.5 * std::pow(10.0, -t.decimals);
    if (std::fabs(v) < half) v = 0.0;  // no "-0"
    char buf[24];
    std::snprintf(buf, sizeof buf, "%.*f", t.decimals, v);
    return buf;
}

std::vector<GaugeZone> gaugeZones(const std::vector<AlertRule>& rules, const GaugeScale& scale) {
    std::vector<GaugeZone> zones;
    for (const AlertRule& rule : rules) {
        if (rule.when == AlertWhen::Bit) continue;
        const float f = gaugeFraction(rule.limit, scale);
        GaugeZone z;
        z.color = rule.color;
        if (rule.when == AlertWhen::Above) {
            z.from = f;
            z.to = 1.0f;
        } else {
            z.from = 0.0f;
            z.to = f;
        }
        if (z.to > z.from) zones.push_back(z);
    }
    return zones;
}

}  // namespace dash
