// The gauge designs on a round plate, declared in gauge_design.h. Their sizes and colours are those
// of docs/gauge-designs.svg, where a plate has a radius of 78 and a rim of 2 around that: every
// number below is in those units. The web page has the same in web/js/model/gauge_plate.js, compared
// by the recorded shapes in test/fixtures/gauge_designs.json.

#include <algorithm>
#include <cmath>

#include "gauge_design.h"

namespace dash {
namespace {

constexpr float kPlateEdge = 79;  // the outside of the rim, which is the radius of the geometry
constexpr float kPi = 3.14159265f;

// The band of a design, from its outer to its inner radius.
struct Band {
    float outer, inner;
};

float bandScale(GaugeThickness t) {
    return t == GaugeThickness::Thin ? 0.65f : (t == GaugeThickness::Thick ? 1.4f : 1.0f);
}
float pointerScale(GaugeThickness t) {
    return t == GaugeThickness::Thin ? 0.6f : (t == GaugeThickness::Thick ? 1.6f : 1.0f);
}

Band bandOf(const GaugeLook& look) {
    Band b{70.5f, 61.5f};  // Zones
    switch (look.design) {
        case GaugeDesign::Peak: b = {70.5f, 57.5f}; break;
        case GaugeDesign::Middle: b = {65.5f, 54.5f}; break;
        case GaugeDesign::Picture: b = {71, 61}; break;
        case GaugeDesign::Rays: b = {71, 57}; break;
        case GaugeDesign::Level: b = {70.5f, 67.5f}; break;    // the edge of the glass
        case GaugeDesign::Rolling: b = {71, 69}; break;        // the line along the ticks
        default: break;
    }
    if (designHasBand(look.design)) b.inner = b.outer - (b.outer - b.inner) * bandScale(look.band);
    return b;
}

// The band of Swell: 3 at the start of the scale, 20 at its end.
constexpr float kSwellOuter = 71;
float swellInner(const GaugeLook& look, float fraction) {
    return kSwellOuter - (3 + 17 * fraction) * bandScale(look.band);
}

// Rays: how many, and what part of the room of one it takes.
constexpr int kRays = 51;
constexpr float kRayShare = 0.4f;

// Level: the glass is filled from kLevelBottom under the middle up to as far above it.
constexpr float kLevelReach = 68;

// Rolling: degrees between two numbers, and how far to the side of the top the scale is seen.
constexpr float kRollingStep = 42;
constexpr float kRollingSide = 78;

// Draws in units of the plate, around a middle.
class Pen {
public:
    Pen(const GaugeGeometry& g, std::vector<GaugeShape>& out) : g_(g), unit_(g.r / kPlateEdge), out_(out) {}

    float px(float units) const { return units * unit_; }
    float x(float units) const { return g_.cx + units * unit_; }
    float y(float units) const { return g_.cy + units * unit_; }

    // A band whose inner radius goes from `inner` to `innerEnd`, between two fractions of the scale.
    void band(float outer, float inner, float innerEnd, float from, float to, uint32_t color, int block = -1) {
        arc(outer, inner, innerEnd, gaugeAngle(g_, from), gaugeAngle(g_, to), color);
        out_.back().block = int16_t(block);
    }
    void band(const Band& b, float from, float to, uint32_t color) { band(b.outer, b.inner, b.inner, from, to, color); }
    void arc(float outer, float inner, float innerEnd, float a0, float a1, uint32_t color) {
        GaugeShape s;
        s.kind = GaugeShape::Kind::Arc;
        s.x = g_.cx;
        s.y = g_.cy;
        s.r0 = px(outer);
        s.r1 = px(inner);
        s.r2 = px(innerEnd);
        s.a0 = a0;
        s.a1 = a1;
        s.color = color;
        out_.push_back(s);
    }
    void disc(float r, uint32_t color) {
        GaugeShape s;
        s.kind = GaugeShape::Kind::Disc;
        s.x = g_.cx;
        s.y = g_.cy;
        s.r = px(r);
        s.color = color;
        out_.push_back(s);
    }
    // The last shape is the plate, or the empty part of a meter.
    void veil(GaugeShape::Veil v) { out_.back().veil = v; }
    // What of a disc lies between two heights.
    void slice(float r, float top, float bottom, uint32_t color) {
        disc(r, color);
        out_.back().cut = true;
        out_.back().y0 = y(top);
        out_.back().y1 = y(bottom);
    }
    // A line along the radius at angle `a`, from `from` to `to`, half as wide as `w0` and `w1`.
    void spoke(float a, float from, float to, float w0, float w1, uint32_t color) {
        GaugeShape s;
        s.kind = GaugeShape::Kind::Line;
        s.flat = true;
        gaugePoint(g_, a, px(from), s.x, s.y);
        gaugePoint(g_, a, px(to), s.x1, s.y1);
        s.t0 = px(w0);
        s.t1 = px(w1);
        s.color = color;
        out_.push_back(s);
    }
    void number(float a, float r, float size, const std::string& text, uint32_t color) {
        GaugeShape s;
        s.kind = GaugeShape::Kind::Text;
        gaugePoint(g_, a, px(r), s.x, s.y);
        s.size = px(size);
        s.text = text;
        s.color = color;
        out_.push_back(s);
    }

private:
    const GaugeGeometry& g_;
    float unit_;
    std::vector<GaugeShape>& out_;
};

uint32_t behindOf(const LookColors& c, uint32_t background) {
    return c[LookRole::Face] != kNoColor ? c[LookRole::Face] : background;
}

// The angles on both sides of a glass at the height of `fraction`.
float levelAngle(float fraction) {
    const float y = kLevelReach * (1 - 2 * fraction);
    return std::asin(std::max(-1.0f, std::min(1.0f, y / kLevelReach))) * 180 / kPi;
}

// Rolling: where a value of the scale is, turned so that `at` is on top.
float rollingAngle(const GaugeTicks& t, double value, double at) {
    return float(270 + (value - at) / t.step * kRollingStep);
}

void rollingShapes(Pen& pen, const GaugeLook& look, const LookColors& c, const GaugeValue& v, const ValueShapeColors& vc) {
    const GaugeTicks t = designTicks(look.design, v.scale, 0);
    const double at = v.scale.min + double(v.fresh ? v.fraction : 0.0f) * (double(v.scale.max) - v.scale.min);
    const double side = t.step * kRollingSide / kRollingStep;
    for (const GaugeZone& z : v.zones) {
        const double range = double(v.scale.max) - v.scale.min;
        const double from = std::max(v.scale.min + z.from * range, at - side), to = std::min(v.scale.min + z.to * range, at + side);
        if (to > from) pen.arc(71, 66, 66, rollingAngle(t, from, at), rollingAngle(t, to, at), z.color);
    }
    const double minor = t.step / t.minors;
    const int first = int(std::ceil((std::max<double>(v.scale.min, at - side) - t.first) / minor - 1e-4));
    const int last = int(std::floor((std::min<double>(v.scale.max, at + side) - t.first) / minor + 1e-4));
    for (int i = first; i <= last; ++i) {
        const bool major = (i % t.minors + t.minors) % t.minors == 0;
        if (!major && !look.minorTicks) continue;
        const double value = t.first + i * minor;
        const float a = rollingAngle(t, value, at);
        if (!major) {
            pen.spoke(a, 62, 70, 0.75f, 0.75f, c[LookRole::Minor]);
            continue;
        }
        pen.spoke(a, 56, 70, 1.5f, 1.5f, c[LookRole::Major]);
        if (look.scaleNumbers) pen.number(a, 43.5f, 14, gaugeTickText(t, value), c[LookRole::Numbers]);
    }
    if (v.fresh && v.peak >= 0) {
        const float a = rollingAngle(t, v.scale.min + double(v.peak) * (double(v.scale.max) - v.scale.min), at);
        if (std::fabs(a - 270) <= kRollingSide) pen.spoke(a, 53, 74, 1.5f, 1.5f, c[LookRole::Digits]);
    }
    const uint32_t color = !v.fresh ? vc.stale : (v.color != kNoColor ? v.color : c[LookRole::Needle]);
    pen.spoke(270, 77, 60, 7 * pointerScale(look.needle), 0, color);
}

}  // namespace

void dialShapes(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c, const std::vector<GaugeValue>& values,
                std::vector<GaugeShape>& out) {
    out.clear();
    if (values.empty()) return;
    Pen pen(g, out);
    const GaugeValue& v = values[0];
    const uint32_t rim = c[LookRole::Rim], track = c[LookRole::Track];
    const uint32_t base = behindOf(c, 0x000000);
    if (c[LookRole::Face] != kNoColor) {
        pen.disc(rim != kNoColor ? 78 : kPlateEdge, c[LookRole::Face]);
        pen.veil(GaugeShape::Veil::Face);
    }
    if (rim != kNoColor) pen.arc(kPlateEdge, 77, 77, 0, 360, rim);

    const Band b = bandOf(look);
    // The empty band, and the zones of the alerts in it, dimmed.
    const auto emptyBand = [&](const auto& draw, float dim) {
        if (track != kNoColor) {
            draw(0.0f, 1.0f, track);
            pen.veil(GaugeShape::Veil::Track);
        }
        for (const GaugeZone& z : v.zones) draw(z.from, z.to, mixColor(z.color, base, dim));
    };
    switch (look.design) {
        case GaugeDesign::Zones:
            if (v.low > 0) pen.band(b, 0, v.low, c[LookRole::Low]);
            if (v.high > v.low) pen.band(b, v.low, v.high, c[LookRole::Fill]);
            if (v.high < 1) pen.band(b, v.high, 1, c[LookRole::High]);
            break;
        case GaugeDesign::Swell:
            emptyBand([&](float from, float to, uint32_t color) {
                pen.band(kSwellOuter, swellInner(look, from), swellInner(look, to), from, to, color);
            }, 0.5f);
            break;
        case GaugeDesign::Rays:
            for (int i = 0; i < kRays; ++i) {
                float from, to;
                blockPlace(kRays, kRayShare, i, from, to);
                const GaugeZone* z = zoneAt(v.zones, (from + to) / 2);
                const uint32_t color = z != nullptr ? mixColor(z->color, base, 0.5f) : track;
                if (color == kNoColor) continue;
                pen.band(b.outer, b.inner, b.inner, from, to, color, i);
                if (z == nullptr) pen.veil(GaugeShape::Veil::Track);
            }
            break;
        case GaugeDesign::Level:
            if (track != kNoColor) {
                pen.arc(b.outer, b.inner, b.inner, 0, 360, track);
                pen.veil(GaugeShape::Veil::Track);
            }
            for (const GaugeZone& z : v.zones) {  // on both sides of the glass
                const float low = levelAngle(z.from), high = levelAngle(z.to);
                pen.arc(b.outer, b.inner, b.inner, high, low, z.color);
                pen.arc(b.outer, b.inner, b.inner, 180 - low, 180 - high, z.color);
            }
            break;
        case GaugeDesign::Rolling:
            if (track != kNoColor) {
                pen.band(b, 0, 1, track);
                pen.veil(GaugeShape::Veil::Track);
            }
            break;
        default:
            emptyBand([&](float from, float to, uint32_t color) { pen.band(b, from, to, color); }, 0.6f);
            break;
    }
}

void valueShapes(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c, const std::vector<GaugeValue>& values,
                 const ValueShapeColors& vc, std::vector<GaugeShape>& out) {
    out.clear();
    if (values.empty()) return;
    Pen pen(g, out);
    const GaugeValue& v = values[0];
    const Band b = bandOf(look);
    const float f = v.fresh ? std::max(0.0f, std::min(1.0f, v.fraction)) : 0.0f;
    const uint32_t behind = behindOf(c, vc.background);
    const bool own = v.color == kNoColor;
    // A filled stretch, in a zone's colour where it crosses one.
    const auto fill = [&](float from, float to, const auto& draw) {
        if (!v.fresh || to - from < 0.002f) return;
        for (const ZonePiece& p : zonePieces(v.zones, from, to)) {
            draw(p.from, p.to, !own ? v.color : (p.zone != nullptr ? p.zone->color : c[LookRole::Fill]));
        }
    };
    const auto pointer = [&](float a, float from, float to, float halfWidth) {
        const uint32_t color = !v.fresh ? vc.stale : (own ? c[LookRole::Needle] : v.color);
        pen.spoke(a, from, to, halfWidth, halfWidth, color);
    };
    const float k = pointerScale(look.needle);

    switch (look.design) {
        case GaugeDesign::Zones: {
            const float a = gaugeAngle(g, f);
            pen.spoke(a, 55, 77, 2.5f * k + 2.5f, 2.5f * k + 2.5f, behind);
            pen.veil(GaugeShape::Veil::Face);
            pointer(a, 56, 76, 2.5f * k);
            break;
        }
        case GaugeDesign::Middle:
            fill(std::min(v.middle, f), std::max(v.middle, f), [&](float from, float to, uint32_t color) { pen.band(b, from, to, color); });
            pen.spoke(gaugeAngle(g, v.middle), 50, 69, 1.5f, 1.5f, c[LookRole::Needle]);
            break;
        case GaugeDesign::Swell:
            fill(0, f, [&](float from, float to, uint32_t color) {
                pen.band(kSwellOuter, swellInner(look, from), swellInner(look, to), from, to, color);
            });
            break;
        case GaugeDesign::Rays:
            for (int i = 0; v.fresh && i < segmentsLit(f, kRays); ++i) {
                float from, to;
                blockPlace(kRays, kRayShare, i, from, to);
                const GaugeZone* z = zoneAt(v.zones, (from + to) / 2);
                pen.band(b.outer, b.inner, b.inner, from, to, !own ? v.color : (z != nullptr ? z->color : c[LookRole::Fill]), i);
            }
            pointer(gaugeAngle(g, f), 52, 74, 1.5f * k);
            break;
        case GaugeDesign::Level: {
            if (!v.fresh) break;
            const GaugeZone* z = zoneAt(v.zones, f);
            const bool plain = own && z == nullptr;
            const uint32_t color = own && z != nullptr ? z->color : v.color;
            const float top = kLevelReach * (1 - 2 * f);
            pen.slice(kLevelReach, top, kLevelReach, plain ? c[LookRole::Fill] : mixColor(color, 0x000000, 0.68f));
            pen.slice(kLevelReach, top - 1.5f, top + 1.5f, plain ? c[LookRole::Tip] : color);
            break;
        }
        case GaugeDesign::Rolling: rollingShapes(pen, look, c, v, vc); return;
        default: fill(0, f, [&](float from, float to, uint32_t color) { pen.band(b, from, to, color); }); break;
    }
    if (v.peak < 0) return;
    const float a = gaugeAngle(g, std::min(1.0f, v.peak));
    if (look.design == GaugeDesign::Peak) {
        pen.spoke(a, 55, 74, 2.5f, 2.5f, c[LookRole::Tip]);
    } else if (look.design == GaugeDesign::Level) {
        const float y = kLevelReach * (1 - 2 * std::min(1.0f, v.peak));
        pen.slice(kLevelReach, y - 0.75f, y + 0.75f, c[LookRole::Digits]);
    } else {
        pen.spoke(a, b.inner - 3, b.outer + 2, 2.25f, 2.25f, behind);
        pen.veil(GaugeShape::Veil::Face);
        pen.spoke(a, b.inner - 3, b.outer + 2, 1.25f, 1.25f, c[LookRole::Digits]);
    }
}

void blockPlace(int count, float share, int i, float& from, float& to) {
    const float pitch = 1 / (float(count) - (1 - share));  // the last one ends where the scale does
    from = pitch * float(i);
    to = std::min(1.0f, pitch * (float(i) + share));
}

float meterTravel(const GaugeGeometry& g, const GaugeLook& look, const GaugeValue& value) {
    const float unit = g.r / kPlateEdge;
    if (look.design == GaugeDesign::Level) return 2 * kLevelReach * unit;
    if (look.design == GaugeDesign::Rolling) {
        const GaugeTicks t = designTicks(look.design, value.scale, 0);
        return t.step > 0 ? float((double(value.scale.max) - value.scale.min) / t.step) * kRollingStep * kPi / 180 * 70 * unit : 1;
    }
    return g.sweep * kPi / 180 * 70 * unit;
}

std::vector<GaugeText> plateTexts(const GaugeGeometry& g, const GaugeLook& look, bool digits) {
    using What = GaugeText::What;
    std::vector<GaugeText> out;
    const float unit = g.r / kPlateEdge;
    const auto add = [&](What what, float baseline, float size, float room, LookRole color) {
        GaugeText t;
        t.what = what;
        t.x = g.cx;
        t.baseline = g.cy + baseline * unit;
        t.size = size * unit;
        t.room = room * unit;
        t.color = color;
        out.push_back(t);
    };
    // The baselines of the number and of the label under it (Level: above it), and the room.
    float number = 6, label = 26, numberRoom = 104, labelRoom = 88, size = 24;
    switch (look.design) {
        case GaugeDesign::Zones:
        case GaugeDesign::Picture: number = 8; label = 28; break;
        case GaugeDesign::Peak: number = 5; label = 43; labelRoom = 72; break;
        case GaugeDesign::Middle: number = -2; label = 20; numberRoom = 90; labelRoom = 110; break;
        case GaugeDesign::Swell:
        case GaugeDesign::Rays: numberRoom = 92; break;
        case GaugeDesign::Level: number = 24; label = -18; size = 26; numberRoom = 120; labelRoom = 110; break;
        case GaugeDesign::Rolling: number = 26; label = 46; size = 26; numberRoom = 124; labelRoom = 96; break;
        default: break;
    }
    if (digits) {
        add(What::Number, number, size, numberRoom, LookRole::Digits);
        add(What::Label, label, 12, labelRoom, LookRole::Label);
    } else {
        add(What::LabelUnit, look.design == GaugeDesign::Rolling ? 30 : 5, 14, numberRoom, LookRole::Label);
    }
    if (look.design == GaugeDesign::Peak) add(What::Peak, 26, 12, 96, LookRole::Tip);
    return out;
}

}  // namespace dash
