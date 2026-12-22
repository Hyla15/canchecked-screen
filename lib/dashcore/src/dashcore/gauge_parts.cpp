// The gauge designs with more than one value (gauge_parts.h), in the units of docs/gauge-designs.svg.
// Every value has a part of the plate: its meter, its texts, and the patch that an alert colours behind
// those. The web page has the same in web/js/model/gauge_parts.js.

#include "gauge_parts.h"

#include <algorithm>
#include <cmath>

#include "plate_pen.h"

namespace dash {
namespace {

constexpr float kPi = 3.14159265f;

// The meter of a value: an arc, or blocks along one, from angle a0 to a1 (which may be the other way
// round) with its middle at (x, y); or an upright bar at x, from y0 up to y1.
struct Meter {
    enum class Kind : uint8_t { None, Arc, Blocks, Bar };
    Kind kind = Kind::None;
    float x = 0, y = 0;
    float outer = 0, inner = 0;
    float a0 = 0, a1 = 0;
    float y0 = 0, y1 = 0, half = 0;
};

// Gear: how many blocks, and what part of the room of one it takes.
constexpr int kBlocks = 24;
constexpr float kBlockShare = 9.0f / 13;

Meter arcMeter(float middle, float width, float a0, float a1, float x = 0, float y = 0) {
    Meter m;
    m.kind = Meter::Kind::Arc;
    m.x = x;
    m.y = y;
    m.outer = middle + width / 2;
    m.inner = middle - width / 2;
    m.a0 = a0;
    m.a1 = a1;
    return m;
}

Meter meterOf(const GaugeGeometry& g, const GaugeLook& look, size_t i) {
    static constexpr float kTrio[3][2] = {{0, -40}, {-34, 20}, {34, 20}};
    Meter m;
    switch (look.design) {
        case GaugeDesign::Rings:
            m = i == 0 ? arcMeter(66, 9, g.start, g.start + g.sweep) : arcMeter(54, 6, g.start, g.start + g.sweep);
            break;
        case GaugeDesign::Halves:
            if (i == 1) m = arcMeter(66, 9, 120, 240);
            if (i == 2) m = arcMeter(66, 9, 60, -60);
            break;
        case GaugeDesign::Gear:
            if (i == 0) {
                m = arcMeter(66, 11, g.start, g.start + g.sweep);
                m.kind = Meter::Kind::Blocks;
            }
            break;
        case GaugeDesign::Trio:
            if (i < 3) m = arcMeter(22, 5, 135, 405, kTrio[i][0], kTrio[i][1]);
            break;
        case GaugeDesign::Bars:
            m.kind = Meter::Kind::Bar;
            m.x = 36 * (float(i) - 1);
            m.y0 = 30;
            m.y1 = -42;
            m.half = 7 * bandScale(look.band);
            break;
        case GaugeDesign::Quarters:
            if (i > 0) m = arcMeter(66, 9, 95 + 90 * float(i), 175 + 90 * float(i));
            break;
        default: break;
    }
    if (m.kind == Meter::Kind::Arc || m.kind == Meter::Kind::Blocks) m.inner = m.outer - (m.outer - m.inner) * bandScale(look.band);
    return m;
}

// The stretch of a meter between two fractions of its scale.
void stretch(Pen& pen, const Meter& m, float from, float to, uint32_t color) {
    if (m.kind == Meter::Kind::Bar) {
        pen.bar(m.x, m.y0 + (m.y1 - m.y0) * to, m.y0 + (m.y1 - m.y0) * from, m.half, color);
        return;
    }
    const float a = m.a0 + (m.a1 - m.a0) * from, b = m.a0 + (m.a1 - m.a0) * to;
    pen.moveTo(m.x, m.y);
    pen.arc(m.outer, m.inner, m.inner, std::min(a, b), std::max(a, b), color);
    pen.moveTo(0, 0);
}

// Whether the patch of a value lies behind its meter, and not only behind its texts.
bool patchUnderMeter(GaugeDesign d) { return d == GaugeDesign::Trio || d == GaugeDesign::Bars; }

// The part of the plate behind value `i`.
void patch(Pen& pen, GaugeDesign d, size_t i, uint32_t color) {
    switch (d) {
        case GaugeDesign::Rings:
            if (i == 0) pen.slice(50, -50, 11, color);
            else pen.slice(50, 11, 50, color);
            break;
        case GaugeDesign::Halves: {
            static constexpr float kFrom[3] = {180, 90, 0};
            pen.arc(60, 0, 0, kFrom[i], i == 0 ? 360 : kFrom[i] + 90, color);
            break;
        }
        case GaugeDesign::Gear:
            if (i == 1) pen.slice(59, -59, 26, color);
            else pen.slice(59, 26, 59, color);
            break;
        case GaugeDesign::Trio: {
            static constexpr float kFrom[3] = {210, 90, -30};
            pen.arc(77, 0, 0, kFrom[i], kFrom[i] + 120, color);
            break;
        }
        case GaugeDesign::Bars: pen.bar(36 * (float(i) - 1), -57, 52, 16, color); break;
        case GaugeDesign::Quarters:
            if (i == 0) pen.line(pen.x(-56), pen.y(-0.5f), pen.x(56), pen.y(-0.5f), 11.5f, 11.5f, color);
            // Beside the number in the middle, which is as high as 12 degrees at the edge.
            else pen.arc(61, 18, 18, 90 + 90 * float(i) + (i % 2 == 1 ? 12 : 0), 180 + 90 * float(i) - (i % 2 == 1 ? 0 : 12), color);
            break;
        default: break;
    }
}

}  // namespace

void partsDial(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c, const std::vector<GaugeValue>& values,
               std::vector<GaugeShape>& out) {
    Pen pen(g, out);
    const uint32_t rim = c[LookRole::Rim], track = c[LookRole::Track];
    if (c[LookRole::Face] != kNoColor) {
        pen.disc(rim != kNoColor ? 78 : kPlateEdge, c[LookRole::Face]);
        pen.veil(GaugeShape::Veil::Face);
    }
    for (size_t i = 0; i < values.size(); ++i) {
        if (values[i].used && values[i].patch != kNoColor) patch(pen, look.design, i, values[i].patch);
    }
    if (rim != kNoColor) pen.arc(kPlateEdge, 77, 77, 0, 360, rim);
    for (size_t i = 0; i < values.size(); ++i) {
        const GaugeValue& v = values[i];
        const Meter m = meterOf(g, look, i);
        if (!v.used || m.kind == Meter::Kind::None) continue;
        const uint32_t base = patchUnderMeter(look.design) && v.patch != kNoColor ? v.patch : behindOf(c, 0x000000);
        if (m.kind == Meter::Kind::Blocks) {
            for (int k = 0; k < kBlocks; ++k) {
                float from, to;
                blockPlace(kBlocks, kBlockShare, k, from, to);
                const GaugeZone* z = zoneAt(v.zones, (from + to) / 2);
                if (z == nullptr && track == kNoColor) continue;
                stretch(pen, m, from, to, z != nullptr ? mixColor(z->color, base, 0.35f) : track);
                out.back().block = int16_t(k);
                if (z == nullptr) pen.veil(GaugeShape::Veil::Track);
            }
            continue;
        }
        if (track != kNoColor) {
            stretch(pen, m, 0, 1, track);
            pen.veil(GaugeShape::Veil::Track);
        }
        for (const GaugeZone& z : v.zones) stretch(pen, m, z.from, z.to, mixColor(z.color, base, 0.6f));
    }
}

void partsMoving(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c, const std::vector<GaugeValue>& values,
                 const ValueShapeColors& vc, std::vector<GaugeShape>& out) {
    Pen pen(g, out);
    for (size_t i = 0; i < values.size(); ++i) {
        const GaugeValue& v = values[i];
        const Meter m = meterOf(g, look, i);
        if (!v.used || !v.fresh || m.kind == Meter::Kind::None) continue;
        const bool onPatch = patchUnderMeter(look.design) && v.patch != kNoColor;
        const float f = std::max(0.0f, std::min(1.0f, v.fraction));
        const uint32_t own = onPatch ? readableOn(v.fill, v.patch) : v.fill;
        const auto colorIn = [&](const GaugeZone* z) { return v.color != kNoColor ? v.color : (z != nullptr ? z->color : own); };
        if (m.kind == Meter::Kind::Blocks) {
            for (int k = 0; k < segmentsLit(f, kBlocks); ++k) {
                float from, to;
                blockPlace(kBlocks, kBlockShare, k, from, to);
                stretch(pen, m, from, to, colorIn(zoneAt(v.zones, (from + to) / 2)));
                out.back().block = int16_t(k);
            }
        } else if (f >= 0.002f) {
            for (const ZonePiece& p : zonePieces(v.zones, 0, f)) stretch(pen, m, p.from, p.to, colorIn(p.zone));
        }
        if (v.peak < 0) continue;
        // The mark of its highest or lowest, across the meter.
        const float at = std::min(1.0f, v.peak);
        const uint32_t behind = onPatch ? v.patch : behindOf(c, vc.background);
        const uint32_t digits = c[LookRole::Digits] != kNoColor ? c[LookRole::Digits] : 0xFFFFFF;
        const uint32_t mark = onPatch ? readableOn(digits, v.patch) : digits;
        for (const bool edge : {true, false}) {
            const float half = edge ? 2.25f : 1.25f;
            if (m.kind == Meter::Kind::Bar) {
                const float y = pen.y(m.y0 + (m.y1 - m.y0) * at);
                pen.line(pen.x(m.x - m.half - 2), y, pen.x(m.x + m.half + 2), y, half, half, edge ? behind : mark);
            } else {
                pen.moveTo(m.x, m.y);
                pen.spoke(m.a0 + (m.a1 - m.a0) * at, m.inner - 2, m.outer + 2, half, half, edge ? behind : mark);
                pen.moveTo(0, 0);
            }
            if (edge && !onPatch) pen.veil(GaugeShape::Veil::Face);
        }
    }
}

float partTravel(const GaugeGeometry& g, const GaugeLook& look, size_t index) {
    const Meter m = meterOf(g, look, index);
    const float unit = g.r / kPlateEdge;
    if (m.kind == Meter::Kind::Bar) return (m.y0 - m.y1) * unit;
    return std::fabs(m.a1 - m.a0) * kPi / 180 * m.outer * unit;
}

std::vector<GaugeText> partTexts(const GaugeGeometry& g, const GaugeLook& look) {
    using What = GaugeText::What;
    std::vector<GaugeText> out;
    const float unit = g.r / kPlateEdge;
    const auto add = [&](What what, size_t value, float x, float baseline, float size, float room, LookRole color) {
        GaugeText t;
        t.what = what;
        t.value = uint8_t(value);
        t.x = g.cx + x * unit;
        t.baseline = g.cy + baseline * unit;
        t.size = size * unit;
        t.room = room * unit;
        t.color = color;
        out.push_back(t);
    };
    const auto own = [&] { out.back().own = true; };  // in the colour of its value
    switch (look.design) {
        case GaugeDesign::Rings:
            add(What::Number, 0, 0, 4, 24, 90, LookRole::Digits);
            add(What::Label, 0, 0, -20, 11, 76, LookRole::Label);
            add(What::Line, 1, 0, 24, 12, 86, LookRole::Label);
            own();
            break;
        case GaugeDesign::Halves:
            add(What::Number, 0, 0, -6, 24, 108, LookRole::Label);
            own();
            add(What::LabelPeak, 0, 0, -30, 11, 86, LookRole::Label);
            for (size_t i = 1; i <= 2; ++i) {
                const float x = i == 1 ? -24 : 24;
                add(What::Degrees, i, x, 18, 14, 46, LookRole::Label);
                own();
                add(What::Name, i, x, 34, 12, 44, LookRole::Label);
            }
            break;
        case GaugeDesign::Gear:
            add(What::NumberUnit, 0, 0, 42, 12, 80, LookRole::Label);
            add(What::Plain, 1, 0, 18, 56, 104, LookRole::Label);
            own();
            add(What::LabelPeak, 1, 0, -32, 11, 84, LookRole::Label);
            break;
        case GaugeDesign::Trio:
            for (size_t i = 0; i < 3; ++i) {
                const Meter m = meterOf(g, look, i);
                add(What::Plain, i, m.x, m.y + 5, 14, 35, LookRole::Digits);
                add(What::Name, i, m.x, m.y + 30, 12, i == 0 ? 60 : 46, LookRole::Label);
            }
            break;
        case GaugeDesign::Bars:
            for (size_t i = 0; i < 3; ++i) {
                const float x = 36 * (float(i) - 1);
                add(What::Plain, i, x, -48, 12, 31, LookRole::Digits);
                add(What::Name, i, x, 47, 12, 32, LookRole::Label);
            }
            break;
        case GaugeDesign::Quarters:
            add(What::Number, 0, 0, 8, 24, 106, LookRole::Label);
            own();
            add(What::LabelPeak, 0, 0, -40, 9, 74, LookRole::Label);
            out.back().onPatch = false;
            for (size_t i = 1; i <= 4; ++i) {
                const float x = i == 1 || i == 4 ? -30 : 30;
                add(What::Plain, i, x, i <= 2 ? -26 : 36, 13, 34, LookRole::Label);
                own();
                add(What::Name, i, x, i <= 2 ? -14 : 24, 9, 30, LookRole::Label);
            }
            break;
        default: break;
    }
    return out;
}

}  // namespace dash
