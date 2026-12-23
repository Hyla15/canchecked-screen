#pragma once

#include <cstddef>
#include <cstdint>

// The look of a gauge as display.json stores it (an item's "look", the root's "gaugeLook"):
// its design, options and colours. The shapes are in gauge_design.h; the web page has the
// same rules in web/js/model/gauge_design.js. Only what differs from the design's defaults
// is stored; a missing look is Classic with its defaults: the gauge as it was before there
// were designs.

namespace dash {

// The designs. Classic is the gauge as it was before there were designs; Sport and Vintage have
// a whole round dial with a rim; Ring and Segments are a thick band with the digits in the
// middle. The ones after those lie on a round plate with a thin rim (docs/gauge-designs.svg, by
// their numbers there: 7, 10 to 15, 17 and 4; gauge_plate.cpp), and from Rings on they show more than
// one value (2, 5, 6, 8, 9 and 16; gauge_parts.cpp).
enum class GaugeDesign : uint8_t {
    Classic, Sport, Ring, Segments, Vintage,
    Zones, Peak, Middle, Picture, Swell, Rays, Level, Rolling, Limit,
    Rings, Halves, Gear, Trio, Bars, Quarters,
    // The looks of items that are no gauge of a value, by their colours only (g_meter.h, graph.h, map_panel.h). No gauge can have them.
    GMeter, Graph, Map,
};
constexpr size_t kGaugeDesigns = 20;  // of the gauges
const char* gaugeDesignName(GaugeDesign d);
bool gaugeDesignFromName(const char* name, GaugeDesign& out);
constexpr bool designHasPlate(GaugeDesign d) { return d >= GaugeDesign::Zones; }
// How many values it shows, and the most of any design.
constexpr size_t designValues(GaugeDesign d) {
    switch (d) {
        case GaugeDesign::Rings:
        case GaugeDesign::Gear: return 2;
        case GaugeDesign::Halves:
        case GaugeDesign::Trio:
        case GaugeDesign::Bars: return 3;
        case GaugeDesign::Quarters: return 5;
        default: return 1;
    }
}
constexpr size_t kMaxGaugeValues = 5;
// The colour of value `i` of a design with more than one: of its meter, or of its number when it has
// none (0xRRGGBB).
uint32_t designValueColor(GaugeDesign d, size_t i);
// Smallest outer radius of a design's dial; a smaller place shows the number.
float gaugeDesignMinRadius(GaugeDesign d);

// How much of a circle the scale takes: Auto picks 270° or, in a wide place, 180°.
enum class GaugeArc : uint8_t { Auto, A270, A240, A180 };
const char* gaugeArcName(GaugeArc a);
bool gaugeArcFromName(const char* name, GaugeArc& out);

enum class GaugeThickness : uint8_t { Thin, Normal, Thick };
const char* gaugeThicknessName(GaugeThickness t);
bool gaugeThicknessFromName(const char* name, GaugeThickness& out);

// Every colour a gauge can have, in the order the look editor shows them. Segments call the
// lit blocks Fill and the unlit ones Track. Low and High are the outer zones of Zones, which has
// Fill between them. Needle is also the pointer of a design without a needle, and Tip what
// stands out of a filled part (the mark of Peak and of Limit, the surface of Level). Low is also the line
// of Limit while the engine is cold.
enum class LookRole : uint8_t {
    Face, Rim, Track, Low, Fill, High, Major, Minor, Numbers, Needle, Tip, Hub, Digits, Label, Unit,
};
constexpr size_t kLookRoles = 15;
const char* lookRoleName(LookRole r);
bool lookRoleFromName(const char* name, LookRole& out);

// A default colour: "#RRGGBB", "none" (see-through) or a theme colour ("@label");
// nullptr: the design has no such colour.
const char* designDefaultColor(GaugeDesign d, LookRole r);
bool designMinorTicks(GaugeDesign d);
bool designHasNeedle(GaugeDesign d);  // a needle or a pointer whose thickness can be chosen
bool designHasBand(GaugeDesign d);    // an arc or blocks whose thickness can be chosen
// Whether a part can be left out ("none"): the dial, the empty part of a band, and the rim of a plate.
bool designCanLeaveOut(GaugeDesign d, LookRole r);
// The dial and the empty part of a band can also let through what lies behind them.
constexpr bool roleHasOpacity(LookRole r) { return r == LookRole::Face || r == LookRole::Track; }
// How much of it they hide by default, in percent.
constexpr uint8_t designOpacity(GaugeDesign d, LookRole r) {
    return d == GaugeDesign::Picture && r == LookRole::Track ? 45 : 100;
}

constexpr uint32_t kNoColor = 0xFFFFFFFFu;  // see-through, or a colour the design lacks

struct GaugeLook {
    GaugeDesign design = GaugeDesign::Classic;
    GaugeArc arc = GaugeArc::Auto;
    bool scaleNumbers = true;
    bool minorTicks = true;  // the design's default unless set
    GaugeThickness needle = GaugeThickness::Normal;
    GaugeThickness band = GaugeThickness::Normal;
    // Colours that differ from the design's defaults: bit i of `own` is role i, its colour in
    // colors[i] (0xRRGGBB, or kNoColor: "none").
    uint32_t own = 0;
    uint32_t colors[kLookRoles] = {};
    // How much of what lies behind them these hide, 1 to 100 percent; the design's unless set.
    uint8_t faceOpacity = 100, trackOpacity = 100;

    bool hasOwn(LookRole r) const { return (own >> unsigned(r)) & 1u; }
    // Sets role `r` to `rgb` (kNoColor: none, where the design can do without); the default
    // colour, a colour the design lacks or none for another role is not kept.
    void setColor(LookRole r, uint32_t rgb);
    uint8_t opacity(LookRole r) const { return r == LookRole::Face ? faceOpacity : (r == LookRole::Track ? trackOpacity : 100); }
    void setOpacity(LookRole r, int percent);
    bool operator==(const GaugeLook& o) const;
    bool operator!=(const GaugeLook& o) const { return !(*this == o); }
};

// A design with all its defaults.
GaugeLook defaultLook(GaugeDesign d);
// Classic with every default: nothing to store.
bool isDefaultLook(const GaugeLook& l);

}  // namespace dash
