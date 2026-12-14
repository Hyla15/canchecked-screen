#pragma once

#include <cstddef>
#include <cstdint>

// The look of a gauge as display.json stores it (an item's "look", the root's "gaugeLook"):
// its design, options and colours. The shapes are in gauge_design.h; the web page has the
// same rules in web/js/model/gauge_design.js. Only what differs from the design's defaults
// is stored; a missing look is Classic with its defaults: the gauge as it was before there
// were designs.

namespace dash {

// The five designs. Classic is the gauge as it was before there were designs; Sport and
// Vintage have a whole round dial with a rim; Ring and Segments are a thick band with the
// digits in the middle.
enum class GaugeDesign : uint8_t { Classic, Sport, Ring, Segments, Vintage };
constexpr size_t kGaugeDesigns = 5;
const char* gaugeDesignName(GaugeDesign d);
bool gaugeDesignFromName(const char* name, GaugeDesign& out);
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
// lit blocks Fill and the unlit ones Track.
enum class LookRole : uint8_t { Face, Rim, Track, Fill, Major, Minor, Numbers, Needle, Tip, Hub, Digits, Label, Unit };
constexpr size_t kLookRoles = 13;
const char* lookRoleName(LookRole r);
bool lookRoleFromName(const char* name, LookRole& out);

// A default colour: "#RRGGBB", "none" (see-through) or a theme colour ("@label");
// nullptr: the design has no such colour.
const char* designDefaultColor(GaugeDesign d, LookRole r);
inline bool designHasRole(GaugeDesign d, LookRole r) { return designDefaultColor(d, r) != nullptr; }
bool designMinorTicks(GaugeDesign d);
bool designHasNeedle(GaugeDesign d);  // Classic, Sport, Vintage
bool designHasBand(GaugeDesign d);    // Ring, Segments

constexpr uint32_t kNoColor = 0xFFFFFFFFu;  // see-through, or a colour the design lacks

struct GaugeLook {
    GaugeDesign design = GaugeDesign::Classic;
    GaugeArc arc = GaugeArc::Auto;
    bool scaleNumbers = true;
    bool minorTicks = true;  // the design's default unless set
    GaugeThickness needle = GaugeThickness::Normal;
    GaugeThickness band = GaugeThickness::Normal;
    // Colours that differ from the design's defaults: bit i of `own` is role i, its colour in
    // colors[i] (0xRRGGBB, or kNoColor: "none", the dial only).
    uint16_t own = 0;
    uint32_t colors[kLookRoles] = {};

    bool hasOwn(LookRole r) const { return (own >> unsigned(r)) & 1u; }
    // Sets role `r` to `rgb` (kNoColor: none, the dial only); the default colour, a colour the
    // design lacks or none for another role is not kept.
    void setColor(LookRole r, uint32_t rgb);
    bool operator==(const GaugeLook& o) const;
    bool operator!=(const GaugeLook& o) const { return !(*this == o); }
};

// A design with all its defaults.
GaugeLook defaultLook(GaugeDesign d);
// Classic with every default: nothing to store.
bool isDefaultLook(const GaugeLook& l);

}  // namespace dash
