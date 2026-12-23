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
constexpr float kPad = 2.0f;  // pixels kept free at the widget's edges

// The geometry only needs a design's family.
enum class Family : uint8_t { Classic, Face, Band };

Family familyOf(GaugeDesign d) {
    switch (d) {
        case GaugeDesign::Sport:
        case GaugeDesign::Vintage: return Family::Face;
        case GaugeDesign::Ring:
        case GaugeDesign::Segments: return Family::Band;
        default: break;
    }
    return Family::Classic;
}

// Round dial: how far its drawing reaches below the centre (x r).
float openBelow(Family f) { return f == Family::Face ? 1.0f : (f == Family::Band ? 0.80f : 0.74f); }

// Half dial (180°): room under the centre line for the text (x r).
float roomBelow(Family f, bool digits) {
    if (f == Family::Band) return 0.36f;
    if (f == Family::Face) return digits ? 0.70f : 0.40f;
    return digits ? 0.66f : 0.36f;
}

// Text boxes: top, bottom and half width in x r from the centre (web/js/model/gauge.js TEXT).
struct TextBox {
    float top, bottom, halfW;
};
struct TextBoxes {
    TextBox number, label, only;
};
const TextBoxes kText[3][2] = {
    // Classic: round, half
    {{{0.12f, 0.46f, 0.46f}, {0.50f, 0.70f, 0.40f}, {0.22f, 0.50f, 0.42f}},
     {{0.10f, 0.46f, 0.90f}, {0.46f, 0.66f, 0.80f}, {0.08f, 0.36f, 0.80f}}},
    // Face (Sport, Vintage)
    {{{0.24f, 0.52f, 0.40f}, {0.55f, 0.73f, 0.34f}, {0.30f, 0.58f, 0.40f}},
     {{0.10f, 0.46f, 0.80f}, {0.46f, 0.62f, 0.72f}, {0.08f, 0.32f, 0.72f}}},
    // Band (Ring, Segments)
    {{{-0.30f, 0.24f, 0.58f}, {0.30f, 0.52f, 0.40f}, {-0.16f, 0.16f, 0.50f}},
     {{-0.56f, -0.04f, 0.58f}, {0.06f, 0.32f, 0.80f}, {-0.40f, -0.08f, 0.55f}}},
};

// The scale on a plate: 270°, unless the look or the design says otherwise.
void plateScale(GaugeDesign design, GaugeArc arc, float& start, float& sweep) {
    if (design == GaugeDesign::Rolling) {
        start = 192;
        sweep = 156;
    } else if (arc == GaugeArc::A180 || (arc == GaugeArc::Auto && design == GaugeDesign::Middle)) {
        start = sweep = 180;
    } else {
        start = arc == GaugeArc::A240 ? 150 : 135;
        sweep = arc == GaugeArc::A240 ? 240 : 270;
    }
}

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

// Round ends around lo..hi: whole steps of 1, 2 or 5 x 10^n, at most ten of them. What lies
// outside the last whole step may be lost when it is at most a twentieth of the scale.
void roundEnds(double& lo, double& hi) {
    const double range = hi - lo, least = range / 10, slack = range / 20;
    double step = std::pow(10.0, std::floor(std::log10(least)));
    for (double m : {1.0, 2.0, 5.0, 10.0}) {
        if (m * step < least * (1 - kTol)) continue;
        step *= m;
        break;
    }
    lo = std::floor((lo + slack) / step) * step;
    hi = std::ceil((hi - slack) / step) * step;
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

bool defaultGaugeMiddle(const ValueSource& source, float& out) {
    if (!source.fromCan()) {  // both ways from nothing
        if (source.kind == ValueSource::Kind::Motion && !motionInfo(source.motion).twoWays) return false;
        out = 0;
        return true;
    }
    if (source.kind != ValueSource::Kind::Channel) return false;
    switch (source.channel) {
        case Channel::Afr:
        case Channel::AfrTarget: out = 14.7f; return true;
        case Channel::Lambda:
        case Channel::LambdaTarget: out = 1.0f; return true;
        default: return false;
    }
}

GaugeScale defaultGaugeScale(const CatalogEntry& e) {
    GaugeScale s;
    if (e.source.kind == ValueSource::Kind::Channel && defaultGaugeScale(e.source.channel, s)) return s;
    if (e.hasScale) return GaugeScale{e.scaleMin, e.scaleMax};
    if (e.hasRange && e.rangeMin < e.rangeMax) {
        s.min = e.rangeMin;
        s.max = e.rangeMax;
    }
    return s;
}

GaugeScale gaugeScaleFor(const CatalogEntry& e, const ScreenValue* overrides, const ShownUnitInfo* in) {
    GaugeScale s = defaultGaugeScale(e);
    bool ownMin = overrides != nullptr && overrides->hasGaugeMin;
    bool ownMax = overrides != nullptr && overrides->hasGaugeMax;
    const float min = ownMin ? overrides->gaugeMin : s.min;
    const float max = ownMax ? overrides->gaugeMax : s.max;
    if (min < max) {
        s.min = min;
        s.max = max;
    } else {
        ownMin = ownMax = false;
    }
    if (in == nullptr || in->shown.isIdentity()) return s;
    const double lo = shownNumber(*in, s.min), hi = shownNumber(*in, s.max);
    const auto typed = [&](bool own, double v) { return own && decimalsOf(v) <= in->decimals + 1; };
    double roundLo = lo, roundHi = hi;
    roundEnds(roundLo, roundHi);
    s.min = float(typed(ownMin, lo) ? lo : roundLo);
    s.max = float(typed(ownMax, hi) ? hi : roundHi);
    return s;
}

GaugeGeometry gaugeGeometry(int16_t w, int16_t h, WidgetStyle style) {
    return gaugeGeometry(w, h, style, GaugeDesign::Classic, GaugeArc::Auto);
}

GaugeGeometry gaugeGeometry(int16_t w, int16_t h, WidgetStyle style, GaugeDesign design, GaugeArc arc) {
    GaugeGeometry g;
    g.design = design;
    g.minRadius = gaugeDesignMinRadius(design);
    const float width = float(w) - 2 * kPad;
    const float height = float(h) - 2 * kPad;
    if (width <= 0 || height <= 0) return g;
    if (designHasPlate(design)) {
        g.cx = float(w) / 2;
        g.cy = float(h) / 2;
        g.r = std::floor(std::fmin(width, height) / 2);
        g.bottom = 1;
        plateScale(design, arc, g.start, g.sweep);
        return g;
    }
    const Family family = familyOf(design);
    const bool digits = style == WidgetStyle::Both;
    const float open = openBelow(family);
    const float below = roomBelow(family, digits);
    const float r270 = std::fmin(width / 2, height / (1 + open));
    const float r180 = std::fmin(width / 2, height / (1 + below));
    const bool half = arc == GaugeArc::A180 || (arc == GaugeArc::Auto && r180 > r270 * 1.08f);
    g.cx = float(w) / 2;
    if (!half) {
        g.r = std::floor(r270);
        g.start = arc == GaugeArc::A240 ? 150 : 135;
        g.sweep = arc == GaugeArc::A240 ? 240 : 270;
        g.cy = height >= 2 * g.r ? float(h) / 2 : kPad + (height - (1 + open) * g.r) / 2 + g.r;
        g.bottom = open;
    } else {
        g.r = std::floor(r180);
        g.start = 180;
        g.sweep = 180;
        g.half = true;
        g.cy = kPad + (height - (1 + below) * g.r) / 2 + g.r;
        g.bottom = below;
    }
    const TextBoxes& t = kText[int(family)][half ? 1 : 0];
    const auto at = [&](const TextBox& b) {
        return box(g.cx, g.cy + b.top * g.r, g.cy + b.bottom * g.r, b.halfW * g.r);
    };
    if (digits) {
        g.number = at(t.number);
        g.label = at(t.label);
    } else {
        g.label = at(t.only);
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

std::vector<GaugeZone> gaugeZones(const std::vector<AlertRule>& rules, const GaugeScale& scale, const Conversion& shown) {
    std::vector<GaugeZone> zones;
    for (const AlertRule& rule : rules) {
        if (rule.when == AlertWhen::Bit) continue;
        const float f = gaugeFraction(float(shown.apply(rule.limit)), scale);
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
