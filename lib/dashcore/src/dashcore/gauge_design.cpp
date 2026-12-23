#include "gauge_design.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "text_util.h"

namespace dash {
namespace {

constexpr float kPi = 3.14159265f;

struct DefaultColor {
    GaugeDesign design;
    LookRole role;
    const char* color;
};

// Each design's colours (web/js/model/gauge_design.js DESIGN_DEFAULTS has the same table;
// test/js/gauge.test.mjs compares them). "@x": the theme's colour x; "none": see-through.
const DefaultColor kDefaults[] = {
    {GaugeDesign::Classic, LookRole::Face, "none"},
    {GaugeDesign::Classic, LookRole::Rim, "@label"},
    {GaugeDesign::Classic, LookRole::Major, "@unit"},
    {GaugeDesign::Classic, LookRole::Minor, "@label"},
    {GaugeDesign::Classic, LookRole::Numbers, "@unit"},
    {GaugeDesign::Classic, LookRole::Needle, "@needle"},
    {GaugeDesign::Classic, LookRole::Hub, "@needle"},
    {GaugeDesign::Classic, LookRole::Digits, "@value"},
    {GaugeDesign::Classic, LookRole::Label, "@label"},
    {GaugeDesign::Classic, LookRole::Unit, "@unit"},

    {GaugeDesign::Sport, LookRole::Face, "#0B0B0E"},
    {GaugeDesign::Sport, LookRole::Rim, "#E0262C"},
    {GaugeDesign::Sport, LookRole::Major, "#F4F4F4"},
    {GaugeDesign::Sport, LookRole::Minor, "#8C8C8C"},
    {GaugeDesign::Sport, LookRole::Numbers, "#FFFFFF"},
    {GaugeDesign::Sport, LookRole::Needle, "#FF6A1A"},
    {GaugeDesign::Sport, LookRole::Tip, "#FFE45C"},
    {GaugeDesign::Sport, LookRole::Hub, "#2C2C30"},
    {GaugeDesign::Sport, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Sport, LookRole::Label, "#9C9C9C"},
    {GaugeDesign::Sport, LookRole::Unit, "#CCCCCC"},

    {GaugeDesign::Ring, LookRole::Face, "none"},
    {GaugeDesign::Ring, LookRole::Track, "#25313B"},
    {GaugeDesign::Ring, LookRole::Fill, "#1FC8F0"},
    {GaugeDesign::Ring, LookRole::Major, "#5A6670"},
    {GaugeDesign::Ring, LookRole::Minor, "#3C464E"},
    {GaugeDesign::Ring, LookRole::Numbers, "#8E9AA4"},
    {GaugeDesign::Ring, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Ring, LookRole::Label, "#8E9AA4"},
    {GaugeDesign::Ring, LookRole::Unit, "#BAC4CC"},

    {GaugeDesign::Segments, LookRole::Face, "none"},
    {GaugeDesign::Segments, LookRole::Track, "#1C2A21"},
    {GaugeDesign::Segments, LookRole::Fill, "#3BE36C"},
    {GaugeDesign::Segments, LookRole::Major, "#4C5C52"},
    {GaugeDesign::Segments, LookRole::Minor, "#33423A"},
    {GaugeDesign::Segments, LookRole::Numbers, "#80A88C"},
    {GaugeDesign::Segments, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Segments, LookRole::Label, "#80A88C"},
    {GaugeDesign::Segments, LookRole::Unit, "#B2CABA"},

    {GaugeDesign::Vintage, LookRole::Face, "#EEE4CC"},
    {GaugeDesign::Vintage, LookRole::Rim, "#BDB8AC"},
    {GaugeDesign::Vintage, LookRole::Major, "#2B2521"},
    {GaugeDesign::Vintage, LookRole::Minor, "#4E443D"},
    {GaugeDesign::Vintage, LookRole::Numbers, "#2B2521"},
    {GaugeDesign::Vintage, LookRole::Needle, "#1F1B19"},
    {GaugeDesign::Vintage, LookRole::Tip, "#B3271C"},
    {GaugeDesign::Vintage, LookRole::Hub, "#3B342F"},
    {GaugeDesign::Vintage, LookRole::Digits, "#2B2521"},
    {GaugeDesign::Vintage, LookRole::Label, "#5C5047"},
    {GaugeDesign::Vintage, LookRole::Unit, "#5C5047"},

    {GaugeDesign::Zones, LookRole::Face, "#000000"},
    {GaugeDesign::Zones, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Zones, LookRole::Low, "#378ADD"},
    {GaugeDesign::Zones, LookRole::Fill, "#D1D1D1"},
    {GaugeDesign::Zones, LookRole::High, "#E24B4A"},
    {GaugeDesign::Zones, LookRole::Needle, "#FFFFFF"},
    {GaugeDesign::Zones, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Zones, LookRole::Label, "#B3B3B3"},
    {GaugeDesign::Zones, LookRole::Unit, "#FFFFFF"},

    {GaugeDesign::Peak, LookRole::Face, "#000000"},
    {GaugeDesign::Peak, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Peak, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Peak, LookRole::Fill, "#378ADD"},
    {GaugeDesign::Peak, LookRole::Tip, "#F0997B"},
    {GaugeDesign::Peak, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Peak, LookRole::Label, "#B3B3B3"},
    {GaugeDesign::Peak, LookRole::Unit, "#FFFFFF"},

    {GaugeDesign::Middle, LookRole::Face, "#000000"},
    {GaugeDesign::Middle, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Middle, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Middle, LookRole::Fill, "#85B7EB"},
    {GaugeDesign::Middle, LookRole::Needle, "#FFFFFF"},
    {GaugeDesign::Middle, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Middle, LookRole::Label, "#B3B3B3"},
    {GaugeDesign::Middle, LookRole::Unit, "#FFFFFF"},

    {GaugeDesign::Picture, LookRole::Face, "none"},
    {GaugeDesign::Picture, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Picture, LookRole::Track, "#000000"},
    {GaugeDesign::Picture, LookRole::Fill, "#F0997B"},
    {GaugeDesign::Picture, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Picture, LookRole::Label, "#FFFFFF"},
    {GaugeDesign::Picture, LookRole::Unit, "#FFFFFF"},

    {GaugeDesign::Swell, LookRole::Face, "#000000"},
    {GaugeDesign::Swell, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Swell, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Swell, LookRole::Fill, "#D85A30"},
    {GaugeDesign::Swell, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Swell, LookRole::Label, "#B3B3B3"},
    {GaugeDesign::Swell, LookRole::Unit, "#FFFFFF"},

    {GaugeDesign::Rays, LookRole::Face, "#000000"},
    {GaugeDesign::Rays, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Rays, LookRole::Track, "#444444"},
    {GaugeDesign::Rays, LookRole::Fill, "#85B7EB"},
    {GaugeDesign::Rays, LookRole::Needle, "#FFFFFF"},
    {GaugeDesign::Rays, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Rays, LookRole::Label, "#B3B3B3"},
    {GaugeDesign::Rays, LookRole::Unit, "#FFFFFF"},

    {GaugeDesign::Level, LookRole::Face, "#000000"},
    {GaugeDesign::Level, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Level, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Level, LookRole::Fill, "#0C447C"},
    {GaugeDesign::Level, LookRole::Tip, "#85B7EB"},
    {GaugeDesign::Level, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Level, LookRole::Label, "#B3B3B3"},
    {GaugeDesign::Level, LookRole::Unit, "#FFFFFF"},

    {GaugeDesign::Rolling, LookRole::Face, "#000000"},
    {GaugeDesign::Rolling, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Rolling, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Rolling, LookRole::Major, "#FFFFFF"},
    {GaugeDesign::Rolling, LookRole::Minor, "#878787"},
    {GaugeDesign::Rolling, LookRole::Numbers, "#B3B3B3"},
    {GaugeDesign::Rolling, LookRole::Needle, "#F0997B"},
    {GaugeDesign::Rolling, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Rolling, LookRole::Label, "#B3B3B3"},
    {GaugeDesign::Rolling, LookRole::Unit, "#FFFFFF"},

    {GaugeDesign::Limit, LookRole::Face, "#000000"},
    {GaugeDesign::Limit, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Limit, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Limit, LookRole::Low, "#85B7EB"},
    {GaugeDesign::Limit, LookRole::Fill, "#378ADD"},
    {GaugeDesign::Limit, LookRole::Tip, "#E24B4A"},
    {GaugeDesign::Limit, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Limit, LookRole::Label, "#B3B3B3"},
    {GaugeDesign::Limit, LookRole::Unit, "#FFFFFF"},

    {GaugeDesign::Rings, LookRole::Face, "#000000"},
    {GaugeDesign::Rings, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Rings, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Rings, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Rings, LookRole::Label, "#B3B3B3"},

    {GaugeDesign::Halves, LookRole::Face, "#000000"},
    {GaugeDesign::Halves, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Halves, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Halves, LookRole::Label, "#B3B3B3"},

    {GaugeDesign::Gear, LookRole::Face, "#000000"},
    {GaugeDesign::Gear, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Gear, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Gear, LookRole::Label, "#B3B3B3"},

    {GaugeDesign::Trio, LookRole::Face, "#000000"},
    {GaugeDesign::Trio, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Trio, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Trio, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Trio, LookRole::Label, "#B3B3B3"},

    {GaugeDesign::Bars, LookRole::Face, "#000000"},
    {GaugeDesign::Bars, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Bars, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Bars, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Bars, LookRole::Label, "#B3B3B3"},

    {GaugeDesign::Quarters, LookRole::Face, "#000000"},
    {GaugeDesign::Quarters, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Quarters, LookRole::Track, "#2C2C2C"},
    {GaugeDesign::Quarters, LookRole::Label, "#B3B3B3"},

    {GaugeDesign::GMeter, LookRole::Face, "#000000"},
    {GaugeDesign::GMeter, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::GMeter, LookRole::Major, "#5E5E5E"},
    {GaugeDesign::GMeter, LookRole::Minor, "#444444"},
    {GaugeDesign::GMeter, LookRole::Fill, "#993C1D"},
    {GaugeDesign::GMeter, LookRole::Needle, "#F0997B"},
    {GaugeDesign::GMeter, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::GMeter, LookRole::Label, "#B3B3B3"},

    {GaugeDesign::Graph, LookRole::Face, "#000000"},
    {GaugeDesign::Graph, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Graph, LookRole::Major, "#878787"},
    {GaugeDesign::Graph, LookRole::Fill, "#F0997B"},
    {GaugeDesign::Graph, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Graph, LookRole::Label, "#B3B3B3"},

    // The cells: Low is rich, Fill is good, High is lean, and Track is one without readings.
    {GaugeDesign::Map, LookRole::Face, "#000000"},
    {GaugeDesign::Map, LookRole::Rim, "#5E5E5E"},
    {GaugeDesign::Map, LookRole::Track, "#242424"},
    {GaugeDesign::Map, LookRole::Low, "#2F7DE1"},
    {GaugeDesign::Map, LookRole::Fill, "#2E9E4F"},
    {GaugeDesign::Map, LookRole::High, "#E8472B"},
    {GaugeDesign::Map, LookRole::Numbers, "#B3B3B3"},
    {GaugeDesign::Map, LookRole::Needle, "#FFFFFF"},
    {GaugeDesign::Map, LookRole::Digits, "#FFFFFF"},
    {GaugeDesign::Map, LookRole::Label, "#B3B3B3"},
};

// Whether a design shows minor ticks unless the look says otherwise (same table in the web).
const struct {
    GaugeDesign design;
    bool minorTicks;
} kMinorTicks[] = {
    {GaugeDesign::Classic, true}, {GaugeDesign::Sport, true},    {GaugeDesign::Ring, false},
    {GaugeDesign::Segments, false}, {GaugeDesign::Vintage, true},  {GaugeDesign::Zones, false},
    {GaugeDesign::Peak, false},     {GaugeDesign::Middle, false},  {GaugeDesign::Picture, false},
    {GaugeDesign::Swell, false},    {GaugeDesign::Rays, false},    {GaugeDesign::Level, false},
    {GaugeDesign::Rolling, true},   {GaugeDesign::Limit, false},   {GaugeDesign::Rings, false},
    {GaugeDesign::Halves, false},   {GaugeDesign::Gear, false},    {GaugeDesign::Trio, false},
    {GaugeDesign::Bars, false},     {GaugeDesign::Quarters, false}, {GaugeDesign::GMeter, false},
    {GaugeDesign::Graph, false},   {GaugeDesign::Map, false},
};

// The colours of the values of a design with more than one (the web's DESIGN_PARTS).
const struct {
    GaugeDesign design;
    uint32_t colors[kMaxGaugeValues];
} kValueColors[] = {
    {GaugeDesign::Rings, {0xD85A30, 0x85B7EB}},
    {GaugeDesign::Halves, {0xFFFFFF, 0x85B7EB, 0xD85A30}},
    {GaugeDesign::Gear, {0xD85A30, 0xFFFFFF}},
    {GaugeDesign::Trio, {0x85B7EB, 0xD85A30, 0xD1D1D1}},
    {GaugeDesign::Bars, {0xD85A30, 0xD85A30, 0xD85A30}},
    {GaugeDesign::Quarters, {0xFFFFFF, 0x85B7EB, 0xD85A30, 0xD1D1D1, 0xF0997B}},
};

const char* const kRoleNames[kLookRoles] = {"face",    "rim",    "track", "low", "fill",   "high",  "major", "minor",
                                            "numbers", "needle", "tip",   "hub", "digits", "label", "unit"};

float needleK(GaugeThickness t) { return t == GaugeThickness::Thin ? 0.6f : (t == GaugeThickness::Thick ? 1.6f : 1.0f); }
float bandK(GaugeThickness t) { return t == GaugeThickness::Thin ? 0.08f : (t == GaugeThickness::Thick ? 0.19f : 0.13f); }
// The rim of the Sport and Vintage dials.
float rimWidth(float r, bool sport) { return std::max(3.0f, r * (sport ? 0.07f : 0.075f)); }

uint32_t themeColor(const char* name, const Theme& t) {
    if (std::strcmp(name, "background") == 0) return t.background;
    if (std::strcmp(name, "value") == 0) return t.value;
    if (std::strcmp(name, "label") == 0) return t.label;
    if (std::strcmp(name, "unit") == 0) return t.unit;
    if (std::strcmp(name, "bar") == 0) return t.bar;
    if (std::strcmp(name, "needle") == 0) return t.needle;
    return 0xFFFFFF;
}

uint32_t orBlack(uint32_t c) { return c == kNoColor ? 0x000000 : c; }

GaugeShape arc(float r0, float r1, float a0, float a1, uint32_t color, bool cap0 = false, bool cap1 = false) {
    GaugeShape s;
    s.kind = GaugeShape::Kind::Arc;
    s.r0 = r0;
    s.r1 = r1;
    s.a0 = a0;
    s.a1 = a1;
    s.color = color;
    s.cap0 = cap0;
    s.cap1 = cap1;
    return s;
}

GaugeShape disc(float x, float y, float r, uint32_t color, bool hole = false) {
    GaugeShape s;
    s.kind = GaugeShape::Kind::Disc;
    s.x = x;
    s.y = y;
    s.r = r;
    s.color = color;
    s.hole = hole;
    return s;
}

GaugeShape line(float x0, float y0, float x1, float y1, float t0, float t1, uint32_t color) {
    GaugeShape s;
    s.kind = GaugeShape::Kind::Line;
    s.x = x0;
    s.y = y0;
    s.x1 = x1;
    s.y1 = y1;
    s.t0 = t0;
    s.t1 = t1;
    s.color = color;
    return s;
}

GaugeShape rect(float x, float y, float w, float h, uint32_t color) {
    GaugeShape s;
    s.kind = GaugeShape::Kind::Rect;
    s.x = x;
    s.y = y;
    s.w = w;
    s.h = h;
    s.color = color;
    return s;
}

GaugeShape veiled(GaugeShape s, GaugeShape::Veil veil) {
    s.veil = veil;
    return s;
}

// The face of a dial, if it has one: a disc, or for a half dial the D shape (semicircle and the box
// under it).
void faceShapes(const GaugeGeometry& g, float rOuter, float rDisc, uint32_t color, std::vector<GaugeShape>& out) {
    constexpr auto kFace = GaugeShape::Veil::Face;
    if (color == kNoColor) return;
    if (!g.half) {
        out.push_back(veiled(disc(g.cx, g.cy, rDisc, color), kFace));
        return;
    }
    const float bottom = g.cy + g.bottom * g.r - 1;
    out.push_back(veiled(arc(rOuter, 0, 180, 360, color), kFace));
    out.push_back(veiled(rect(g.cx - rOuter, g.cy, 2 * rOuter, bottom - g.cy - (g.r - rOuter), color), kFace));
}

void dRim(const GaugeGeometry& g, float w, uint32_t color, std::vector<GaugeShape>& out) {
    const float bottom = g.cy + g.bottom * g.r - 1;
    out.push_back(arc(g.r, g.r - w, 180, 360, color));
    out.push_back(rect(g.cx - g.r, g.cy, w, bottom - g.cy, color));
    out.push_back(rect(g.cx + g.r - w, g.cy, w, bottom - g.cy, color));
    out.push_back(rect(g.cx - g.r, bottom - w, 2 * g.r, w, color));
}

struct ScaleStyle {
    float outer, majorLen, minorLen, majorW, minorW, numSize;
    GaugeFont font;
    bool x1000;
    float x1000Y;
};

// Ticks of a scale from `outer` inwards and the numbers inside them.
void scaleShapes(const GaugeGeometry& g, const GaugeLook& n, const LookColors& c, const GaugeScale& scale,
                 const GaugeTicks& t, const ScaleStyle& st, std::vector<GaugeShape>& out) {
    if (t.majors > 0) {
        const double minorStep = t.step / t.minors;
        const int firstMinor = int(std::ceil((scale.min - t.first) / minorStep - 1e-4));
        const int lastMinor = int(std::floor((scale.max - t.first) / minorStep + 1e-4));
        for (int i = firstMinor; i <= lastMinor; ++i) {
            const bool major = i >= 0 && i % t.minors == 0 && i / t.minors < t.majors;
            if (!major && (t.minors <= 1 || !n.minorTicks)) continue;
            const float a = gaugeAngle(g, gaugeFraction(float(t.first + i * minorStep), scale));
            float x0, y0, x1, y1;
            gaugePoint(g, a, st.outer, x0, y0);
            gaugePoint(g, a, st.outer - (major ? st.majorLen : st.minorLen) + 1, x1, y1);
            const float w = major ? st.majorW : st.minorW;
            out.push_back(line(x0, y0, x1, y1, w, w, major ? c[LookRole::Major] : c[LookRole::Minor]));
        }
    }
    if (n.scaleNumbers && gaugeTickLabels(g.r) && t.majors > 0) {
        for (int k = 0; k < t.majors; ++k) {
            const double v = t.first + k * t.step;
            GaugeShape s;
            s.kind = GaugeShape::Kind::Num;
            s.a = gaugeAngle(g, gaugeFraction(float(v), scale));
            s.rIn = st.outer + 1 - st.majorLen;
            s.size = st.numSize;
            s.text = gaugeTickText(t, v);
            s.color = c[LookRole::Numbers];
            s.font = st.font;
            out.push_back(s);
        }
        if (t.divisor == 1000 && st.x1000) {
            GaugeShape s;
            s.kind = GaugeShape::Kind::Text;
            s.x = g.cx;
            s.y = st.x1000Y;
            s.size = st.font == GaugeFont::SansBold ? st.numSize * 0.6f : st.numSize;
            s.text = "x1000";
            s.color = c[LookRole::Numbers];
            s.font = st.font;
            out.push_back(s);
        }
    }
}

}  // namespace

// ---- names ------------------------------------------------------------------------------

const char* gaugeDesignName(GaugeDesign d) {
    switch (d) {
        case GaugeDesign::Sport: return "sport";
        case GaugeDesign::Ring: return "ring";
        case GaugeDesign::Segments: return "segments";
        case GaugeDesign::Vintage: return "vintage";
        case GaugeDesign::Zones: return "zones";
        case GaugeDesign::Peak: return "peak";
        case GaugeDesign::Middle: return "middle";
        case GaugeDesign::Picture: return "picture";
        case GaugeDesign::Swell: return "swell";
        case GaugeDesign::Rays: return "rays";
        case GaugeDesign::Level: return "level";
        case GaugeDesign::Rolling: return "rolling";
        case GaugeDesign::Limit: return "limit";
        case GaugeDesign::Rings: return "rings";
        case GaugeDesign::Halves: return "halves";
        case GaugeDesign::Gear: return "gear";
        case GaugeDesign::Trio: return "trio";
        case GaugeDesign::Bars: return "bars";
        case GaugeDesign::Quarters: return "quarters";
        case GaugeDesign::GMeter: return "gmeter";
        case GaugeDesign::Graph: return "graph";
        case GaugeDesign::Map: return "map";
        case GaugeDesign::Classic: break;
    }
    return "classic";
}

bool gaugeDesignFromName(const char* name, GaugeDesign& out) {
    return enumFromName(name, gaugeDesignName, 0, kGaugeDesigns, out);
}

float gaugeDesignMinRadius(GaugeDesign d) {
    if (designHasPlate(d)) return 36.0f;
    return d == GaugeDesign::Classic || d == GaugeDesign::Ring ? 24.0f : 32.0f;
}

const char* gaugeArcName(GaugeArc a) {
    switch (a) {
        case GaugeArc::A270: return "270";
        case GaugeArc::A240: return "240";
        case GaugeArc::A180: return "180";
        case GaugeArc::Auto: break;
    }
    return "auto";
}

bool gaugeArcFromName(const char* name, GaugeArc& out) {
    return enumFromName(name, gaugeArcName, 0, size_t(GaugeArc::A180) + 1, out);
}

const char* gaugeThicknessName(GaugeThickness t) {
    return t == GaugeThickness::Thin ? "thin" : (t == GaugeThickness::Thick ? "thick" : "normal");
}

bool gaugeThicknessFromName(const char* name, GaugeThickness& out) {
    return enumFromName(name, gaugeThicknessName, 0, size_t(GaugeThickness::Thick) + 1, out);
}

const char* lookRoleName(LookRole r) { return size_t(r) < kLookRoles ? kRoleNames[size_t(r)] : ""; }

bool lookRoleFromName(const char* name, LookRole& out) {
    return enumFromName(name, lookRoleName, 0, kLookRoles, out);
}

// ---- looks ------------------------------------------------------------------------------

const char* designDefaultColor(GaugeDesign d, LookRole r) {
    for (const DefaultColor& c : kDefaults) {
        if (c.design == d && c.role == r) return c.color;
    }
    return nullptr;
}

bool designMinorTicks(GaugeDesign d) {
    for (const auto& m : kMinorTicks) {
        if (m.design == d) return m.minorTicks;
    }
    return true;
}

uint32_t designValueColor(GaugeDesign d, size_t i) {
    for (const auto& c : kValueColors) {
        if (c.design == d && i < designValues(d)) return c.colors[i];
    }
    return 0xFFFFFF;
}

bool designHasNeedle(GaugeDesign d) {
    switch (d) {
        case GaugeDesign::Classic:
        case GaugeDesign::Sport:
        case GaugeDesign::Vintage:
        case GaugeDesign::Zones:
        case GaugeDesign::Rays:
        case GaugeDesign::Rolling: return true;
        default: return false;
    }
}

bool designHasBand(GaugeDesign d) {
    switch (d) {
        case GaugeDesign::Graph:  // the thickness of its line
        case GaugeDesign::Ring:
        case GaugeDesign::Segments:
        case GaugeDesign::Zones:
        case GaugeDesign::Peak:
        case GaugeDesign::Middle:
        case GaugeDesign::Picture:
        case GaugeDesign::Swell:
        case GaugeDesign::Rays:
        case GaugeDesign::Limit: return true;
        default: return designValues(d) > 1;
    }
}

bool designCanLeaveOut(GaugeDesign d, LookRole r) {
    if (designDefaultColor(d, r) == nullptr) return false;
    return roleHasOpacity(r) || (r == LookRole::Rim && designHasPlate(d));
}

void GaugeLook::setOpacity(LookRole r, int percent) {
    if (!roleHasOpacity(r) || designDefaultColor(design, r) == nullptr) return;
    (r == LookRole::Face ? faceOpacity : trackOpacity) = uint8_t(std::max(1, std::min(100, percent)));
}

void GaugeLook::setColor(LookRole r, uint32_t rgb) {
    const unsigned bit = 1u << unsigned(r);
    own &= ~bit;
    colors[size_t(r)] = 0;
    const char* def = designDefaultColor(design, r);
    if (def == nullptr) return;
    if (rgb == kNoColor) {
        if (!designCanLeaveOut(design, r) || std::strcmp(def, "none") == 0) return;
    } else {
        uint32_t d;
        if (parseHexColor(def, d) && d == (rgb & 0xFFFFFF)) return;
        rgb &= 0xFFFFFF;
    }
    own |= bit;
    colors[size_t(r)] = rgb;
}

bool GaugeLook::operator==(const GaugeLook& o) const {
    if (design != o.design || arc != o.arc || scaleNumbers != o.scaleNumbers || minorTicks != o.minorTicks ||
        own != o.own || faceOpacity != o.faceOpacity || trackOpacity != o.trackOpacity) {
        return false;
    }
    // The needle and band only count for designs that have them (as display.json stores them).
    if (designHasNeedle(design) && needle != o.needle) return false;
    if (designHasBand(design) && band != o.band) return false;
    for (size_t i = 0; i < kLookRoles; ++i) {
        if (hasOwn(LookRole(i)) && colors[i] != o.colors[i]) return false;
    }
    return true;
}

GaugeLook defaultLook(GaugeDesign d) {
    GaugeLook l;
    l.design = d;
    l.minorTicks = designMinorTicks(d);
    l.faceOpacity = designOpacity(d, LookRole::Face);
    l.trackOpacity = designOpacity(d, LookRole::Track);
    return l;
}

bool isDefaultLook(const GaugeLook& l) { return l == defaultLook(GaugeDesign::Classic); }

LookColors lookColors(const GaugeLook& l, const Theme& theme) {
    LookColors out;
    for (size_t i = 0; i < kLookRoles; ++i) {
        const LookRole r = LookRole(i);
        const char* def = designDefaultColor(l.design, r);
        uint32_t c = kNoColor;
        if (def == nullptr) {
            c = kNoColor;
        } else if (l.hasOwn(r)) {
            c = l.colors[i];
        } else if (def[0] == '@') {
            c = themeColor(def + 1, theme);
        } else if (!parseHexColor(def, c)) {
            c = kNoColor;  // "none"
        }
        out.c[i] = c;
    }
    return out;
}

uint32_t mixColor(uint32_t a, uint32_t b, float t) {
    uint32_t out = 0;
    for (int shift = 16; shift >= 0; shift -= 8) {
        const float x = float((a >> shift) & 0xFF);
        const float y = float((b >> shift) & 0xFF);
        float v = std::floor(x + (y - x) * t + 0.5f);
        v = v < 0 ? 0 : (v > 255 ? 255 : v);
        out |= uint32_t(v) << shift;
    }
    return out;
}

// ---- shapes -----------------------------------------------------------------------------

const GaugeZone* zoneAt(const std::vector<GaugeZone>& zones, float f) {
    const GaugeZone* hit = nullptr;
    for (const GaugeZone& z : zones) {
        if (f >= z.from && f <= z.to) hit = &z;
    }
    return hit;
}

std::vector<ZonePiece> zonePieces(const std::vector<GaugeZone>& zones, float from, float to) {
    std::vector<float> cuts = {from, to};
    for (const GaugeZone& z : zones) {
        for (float x : {z.from, z.to}) {
            if (x > from && x < to) cuts.push_back(x);
        }
    }
    std::sort(cuts.begin(), cuts.end());
    std::vector<ZonePiece> out;
    for (size_t i = 0; i + 1 < cuts.size(); ++i) {
        if (cuts[i + 1] - cuts[i] < 1e-6f) continue;
        out.push_back({cuts[i], cuts[i + 1], zoneAt(zones, (cuts[i] + cuts[i + 1]) / 2)});
    }
    return out;
}

GaugeTicks designTicks(GaugeDesign d, const GaugeScale& scale, float r) {
    if (d == GaugeDesign::Sport) return gaugeTicks(scale, r >= 150 ? 8 : (r >= 80 ? 6 : 4));
    if (d == GaugeDesign::Rolling) return gaugeTicks(scale, 10);  // three or four are seen at once
    GaugeTicks t = gaugeTicks(scale, gaugeMaxIntervals(r));
    if (d == GaugeDesign::Vintage && t.minors > 1) t.minors *= 2;  // many fine ticks
    return t;
}

void bandRadii(const GaugeGeometry& g, const GaugeLook& look, float& outer, float& inner) {
    outer = g.r - 1;
    inner = outer - bandK(look.band) * g.r;
}

int segmentCount(const GaugeGeometry& g, const GaugeLook& look) {
    const float band = bandK(look.band) * g.r;
    const float mid = g.r - 1 - band / 2;
    const int n = int(std::lround(g.sweep * kPi / 180.0f * mid / (band * 0.9f)));
    return std::max(10, std::min(48, n));
}

void segmentAngles(const GaugeGeometry& g, int n, int i, float& a0, float& a1) {
    const float pitch = g.sweep / float(n);
    const float gap = pitch * 0.22f;
    a0 = g.start + pitch * float(i) + gap / 2;
    a1 = g.start + pitch * float(i + 1) - gap / 2;
}

int segmentsLit(float fraction, int n) {
    const int lit = int(std::lround(fraction * float(n)));
    return std::max(0, std::min(n, lit));
}

void dialShapes(const GaugeGeometry& g, const GaugeLook& n, const LookColors& c, const GaugeScale& scale,
                const std::vector<GaugeZone>& zones, std::vector<GaugeShape>& out) {
    out.clear();
    const float r = g.r;
    const GaugeTicks t = designTicks(n.design, scale, r);
    const float end = g.start + g.sweep;
    const uint32_t face = c[LookRole::Face];
    const uint32_t base = orBlack(face);

    if (n.design == GaugeDesign::Classic) {
        faceShapes(g, r, r, face, out);
        for (const GaugeZone& z : zones) {
            out.push_back(arc(r, r * 0.9f, gaugeAngle(g, z.from), gaugeAngle(g, z.to), z.color));
        }
        const float edge = std::max(2.0f, std::round(r * 0.018f));
        out.push_back(arc(std::round(r), std::round(r) - edge, g.start, end, c[LookRole::Rim]));
        scaleShapes(g, n, c, scale, t,
                    {r - 1, r * 0.13f, r * 0.065f, std::max(1.0f, r * 0.012f), std::max(0.6f, r * 0.006f),
                     std::max(8.0f, r * 0.1f), GaugeFont::Sans, true, g.cy - r * 0.38f},
                    out);
        return;
    }

    if (n.design == GaugeDesign::Sport || n.design == GaugeDesign::Vintage) {
        const bool sport = n.design == GaugeDesign::Sport;
        const uint32_t rim = c[LookRole::Rim];
        const float rimW = rimWidth(r, sport);
        faceShapes(g, r - rimW, r - rimW + 0.5f, face, out);
        if (g.half) {
            dRim(g, rimW, rim, out);
            if (!sport) out.push_back(arc(r - rimW * 0.5f, r - rimW, 180, 360, mixColor(rim, 0x000000, 0.35f)));
        } else {
            if (sport) {
                out.push_back(arc(r, r - rimW, 0, 360, rim));
            } else {
                out.push_back(arc(r, r - rimW * 0.5f, 0, 360, rim));
                out.push_back(arc(r - rimW * 0.5f, r - rimW, 0, 360, mixColor(rim, 0x000000, 0.35f)));
            }
        }
        const float so = r - rimW - r * (sport ? 0.02f : 0.05f);
        if (sport) {
            for (const GaugeZone& z : zones) {
                out.push_back(arc(r - rimW - r * 0.025f, r - rimW - r * 0.095f, gaugeAngle(g, z.from),
                                  gaugeAngle(g, z.to), z.color));
            }
            scaleShapes(g, n, c, scale, t,
                        {so, r * 0.15f, r * 0.06f, std::max(1.2f, r * 0.016f), std::max(0.6f, r * 0.006f),
                         std::max(9.0f, r * 0.15f), GaugeFont::SansBold, true, g.cy - r * 0.36f},
                        out);
        } else {
            for (const GaugeZone& z : zones) {
                out.push_back(arc(so - r * 0.008f, so - r * 0.05f, gaugeAngle(g, z.from), gaugeAngle(g, z.to), z.color));
            }
            out.push_back(arc(so, so - std::max(1.0f, r * 0.006f), g.start, end, c[LookRole::Major]));
            scaleShapes(g, n, c, scale, t,
                        {so, r * 0.11f, r * 0.045f, std::max(0.9f, r * 0.009f), std::max(0.5f, r * 0.004f),
                         std::max(8.0f, r * 0.12f), GaugeFont::Serif, true, g.cy - r * 0.36f},
                        out);
        }
        return;
    }

    // Ring and Segments: a band with the ticks inside it.
    float rOut, rIn;
    bandRadii(g, n, rOut, rIn);
    faceShapes(g, r, r, face, out);
    const uint32_t track = c[LookRole::Track];
    if (n.design == GaugeDesign::Ring) {
        if (track != kNoColor) out.push_back(veiled(arc(rOut, rIn, g.start, end, track, true, true), GaugeShape::Veil::Track));
        for (const GaugeZone& z : zones) {
            out.push_back(arc(rOut, rIn, gaugeAngle(g, z.from), gaugeAngle(g, z.to), mixColor(z.color, base, 0.65f),
                              z.from <= 0, z.to >= 1));
        }
    } else {
        const int count = segmentCount(g, n);
        for (int i = 0; i < count; ++i) {
            float a0, a1;
            segmentAngles(g, count, i, a0, a1);
            const GaugeZone* z = zoneAt(zones, (float(i) + 0.5f) / float(count));
            if (z == nullptr && track == kNoColor) continue;
            GaugeShape s = arc(rOut, rIn, a0, a1, z ? mixColor(z->color, base, 0.72f) : track);
            s.block = int16_t(i);
            if (z == nullptr) s.veil = GaugeShape::Veil::Track;
            out.push_back(s);
        }
    }
    const float outer = rIn - r * 0.035f;
    // No x1000 in a half band: no room, the label says it.
    scaleShapes(g, n, c, scale, t,
                {outer, r * 0.07f, r * 0.035f, std::max(1.0f, r * 0.01f), std::max(0.6f, r * 0.005f),
                 std::max(8.0f, r * 0.09f), GaugeFont::Sans, !g.half, g.cy - r * 0.42f},
                out);
}

void valueShapes(const GaugeGeometry& g, const GaugeLook& n, const LookColors& c,
                 const std::vector<GaugeZone>& zones, bool fresh, float fraction, const ValueShapeColors& vc,
                 std::vector<GaugeShape>& out) {
    out.clear();
    const float r = g.r;
    const float f = fresh ? std::max(0.0f, std::min(1.0f, fraction)) : 0.0f;
    const float a = gaugeAngle(g, f);
    const float k = needleK(n.needle);
    const bool alert = vc.alert != kNoColor;
    const uint32_t faceOrBg = c[LookRole::Face] != kNoColor ? c[LookRole::Face] : vc.background;

    if (n.design == GaugeDesign::Classic) {
        const uint32_t color = !fresh ? vc.stale : (alert ? vc.alert : c[LookRole::Needle]);
        float tx, ty, bx, by;
        gaugePoint(g, a, r * 0.86f, tx, ty);
        gaugePoint(g, a + 180, r * 0.10f, bx, by);
        const float w = std::max(1.5f, r * 0.03f) * k;
        out.push_back(line(bx, by, tx, ty, w, std::max(0.8f, w * 0.3f), color));
        const float hub = std::max(3.0f, std::round(r * 0.075f));
        out.push_back(disc(g.cx, g.cy, hub, !fresh || alert ? color : c[LookRole::Hub]));
        if (hub >= 6) out.push_back(veiled(disc(g.cx, g.cy, std::floor(hub / 3), faceOrBg, true), GaugeShape::Veil::Face));
        return;
    }

    if (n.design == GaugeDesign::Sport || n.design == GaugeDesign::Vintage) {
        const bool sport = n.design == GaugeDesign::Sport;
        const float rimW = rimWidth(r, sport);
        const float so = r - rimW - r * (sport ? 0.02f : 0.05f);
        const float len = so - r * (sport ? 0.02f : 0.01f);
        const uint32_t color = !fresh ? vc.stale : (alert ? vc.alert : c[LookRole::Needle]);
        const uint32_t tipColor = !fresh ? vc.stale : (alert ? vc.alert : c[LookRole::Tip]);
        float tx, ty, bx, by, fx, fy;
        gaugePoint(g, a, len, tx, ty);
        gaugePoint(g, a + 180, r * (sport ? 0.18f : 0.22f), bx, by);
        const float w = std::max(sport ? 1.5f : 1.1f, r * (sport ? 0.022f : 0.014f)) * k;
        const float tw = std::max(sport ? 0.8f : 0.6f, w * (sport ? 0.3f : 0.4f));
        out.push_back(line(bx, by, tx, ty, w, tw, color));
        gaugePoint(g, a, len * (sport ? 0.72f : 0.78f), fx, fy);
        out.push_back(line(fx, fy, tx, ty, w * (sport ? 0.62f : 0.8f), tw, tipColor));
        if (sport) {
            if (fresh) out.push_back(disc(tx, ty, std::max(2.0f, w * 1.5f), mixColor(tipColor, faceOrBg, 0.5f)));
            out.push_back(disc(tx, ty, std::max(1.2f, w * 0.8f), tipColor));
            out.push_back(disc(g.cx, g.cy, std::max(3.0f, r * 0.09f), c[LookRole::Hub]));
            out.push_back(disc(g.cx, g.cy, std::max(1.5f, r * 0.035f), color));
        } else {
            out.push_back(disc(bx, by, std::max(2.5f, r * 0.05f), color));
            out.push_back(disc(g.cx, g.cy, std::max(3.0f, r * 0.06f), c[LookRole::Hub]));
            out.push_back(disc(g.cx, g.cy, std::max(1.2f, r * 0.022f), c[LookRole::Rim]));
        }
        return;
    }

    float rOut, rIn;
    bandRadii(g, n, rOut, rIn);
    if (n.design == GaugeDesign::Ring) {
        if (!fresh || f < 0.002f) return;
        for (const ZonePiece& p : zonePieces(zones, 0, f)) {
            out.push_back(arc(rOut, rIn, gaugeAngle(g, p.from), gaugeAngle(g, p.to),
                              alert ? vc.alert : (p.zone ? p.zone->color : c[LookRole::Fill]), p.from == 0, p.to == f));
        }
        return;
    }
    const int count = segmentCount(g, n);
    const int lit = fresh ? segmentsLit(f, count) : 0;
    for (int i = 0; i < lit; ++i) {
        float a0, a1;
        segmentAngles(g, count, i, a0, a1);
        const GaugeZone* z = zoneAt(zones, (float(i) + 0.5f) / float(count));
        GaugeShape s = arc(rOut, rIn, a0, a1, alert ? vc.alert : (z ? z->color : c[LookRole::Fill]));
        s.block = int16_t(i);
        out.push_back(s);
    }
}

void peakShapes(const GaugeGeometry& g, const GaugeLook& n, const LookColors& c, float fraction,
                uint32_t background, std::vector<GaugeShape>& out) {
    out.clear();
    const float r = g.r;
    const float a = gaugeAngle(g, std::max(0.0f, std::min(1.0f, fraction)));
    const uint32_t behind = c[LookRole::Face] != kNoColor ? c[LookRole::Face] : background;
    float from, to, w0, w1;
    uint32_t color;
    if (designHasBand(n.design)) {
        bandRadii(g, n, from, to);
        to -= r * 0.04f;
        w0 = w1 = std::max(1.5f, r * 0.016f);
        color = c[LookRole::Digits];
    } else {
        const bool classic = n.design == GaugeDesign::Classic, sport = n.design == GaugeDesign::Sport;
        from = classic ? r : r - rimWidth(r, sport) - r * (sport ? 0.02f : 0.05f);
        to = from - r * 0.2f;
        w0 = std::max(2.5f, r * 0.045f);
        w1 = 0.5f;
        color = c[classic ? LookRole::Needle : LookRole::Tip];
    }
    const float edge = std::max(1.0f, r * 0.012f);
    float x0, y0, x1, y1;
    gaugePoint(g, a, from, x0, y0);
    gaugePoint(g, a, to, x1, y1);
    out.push_back(veiled(line(x0, y0, x1, y1, w0 + edge, w1 + edge, behind), GaugeShape::Veil::Face));
    out.push_back(line(x0, y0, x1, y1, w0, w1, color));
}

}  // namespace dash
