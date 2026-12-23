#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gauge.h"
#include "gauge_look.h"
#include "screen_config.h"

// The look of a gauge: its design, options and colours, as display.json stores it (an item's
// "look", the root's "gaugeLook"), and the shapes each design draws. Pure data and geometry,
// tested on the host; the web page has the same rules in web/js/model/gauge_design.js for its
// previews (test/js/gauge.test.mjs compares the defaults). Classic, Sport, Ring, Segments and
// Vintage are drawn with LovyanGFX (src/display/widgets/value_widget_gauge.cpp), the designs on a
// plate by dashcore itself (gauge_paint.h, src/display/widgets/plate_widget.h).
//
// Only what differs from the design's defaults is stored; a missing look is Classic with its
// defaults: the gauge as it was before there were designs.

namespace dash {

// The colours of a look, resolved against the theme: 0xRRGGBB, or kNoColor.
struct LookColors {
    uint32_t c[kLookRoles] = {};
    uint32_t operator[](LookRole r) const { return c[size_t(r)]; }
};
LookColors lookColors(const GaugeLook& l, const Theme& theme);

// `a` moved a share `t` (0..1) towards `b` (0xRRGGBB each).
uint32_t mixColor(uint32_t a, uint32_t b, float t);

// ---- shapes ---------------------------------------------------------------------------

enum class GaugeFont : uint8_t { Sans, SansBold, Serif };

// One thing to draw, relative to the widget's top-left corner (angles in degrees, 0 to the
// right, clockwise):
//   Arc:  a band from radius r0 (outer) to r1 around the centre, from a0 to a1; cap0/cap1:
//         round ends. On a plate: around (x, y), and its inner radius goes from r1 to r2
//   Disc: a filled circle at (x, y) with radius r; hole: the hub's hole; cut: only what lies
//         between the heights y0 and y1
//   Line: a wedge from (x, y) to (x1, y1), t0/t1 half its width at each end; flat: with straight
//         ends instead of round ones
//   Rect: x, y, w, h
//   Num:  a scale number centred at angle a, its middle `rIn - 0.85 x font height` from the
//         centre, `size` pixels high
//   Text: centred at (x, y), `size` pixels high
struct GaugeShape {
    enum class Kind : uint8_t { Arc, Disc, Line, Rect, Num, Text };
    // What can let the background through: the plate (also where it comes back over something) and
    // the empty part of a meter.
    enum class Veil : uint8_t { None, Face, Track };
    Kind kind = Kind::Disc;
    Veil veil = Veil::None;
    bool cap0 = false, cap1 = false;
    bool hole = false;
    bool flat = false, cut = false;
    GaugeFont font = GaugeFont::Sans;
    int16_t block = -1;  // Segments: the block's index
    float r0 = 0, r1 = 0, r2 = 0, a0 = 0, a1 = 0;
    float x = 0, y = 0, r = 0;
    float y0 = 0;
    float x1 = 0, y1 = 0, t0 = 0, t1 = 0;
    float w = 0, h = 0;
    float a = 0, rIn = 0, size = 0;
    uint32_t color = 0;
    std::string text;
};

// The last zone that has `f` in it, or nullptr.
const GaugeZone* zoneAt(const std::vector<GaugeZone>& zones, float f);

// A filled stretch of the scale in pieces, cut where a zone begins or ends: a filled part has the
// colour of the zone it crosses.
struct ZonePiece {
    float from = 0, to = 0;
    const GaugeZone* zone = nullptr;  // that it lies in; one of the list
};
std::vector<ZonePiece> zonePieces(const std::vector<GaugeZone>& zones, float from, float to);

// Major intervals and minor ticks per major interval of a design.
GaugeTicks designTicks(GaugeDesign d, const GaugeScale& scale, float r);

// Segments: the number of blocks and where block i begins and ends (degrees).
int segmentCount(const GaugeGeometry& g, const GaugeLook& look);
void segmentAngles(const GaugeGeometry& g, int n, int i, float& a0, float& a1);
int segmentsLit(float fraction, int n);

// Ring and Segments: the band's outer and inner radius.
void bandRadii(const GaugeGeometry& g, const GaugeLook& look, float& outer, float& inner);

// The static part of a dial: what is drawn once and kept (face, rim, zones, ticks, numbers).
// The label and digits are drawn by the renderer in the geometry's boxes.
void dialShapes(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c, const GaugeScale& scale,
                const std::vector<GaugeZone>& zones, std::vector<GaugeShape>& out);

// What moves with the value at `fraction` (0..1; fresh false: no value): the needle and hub,
// the filled part of a Ring, or the lit blocks of Segments. `alert`: the alert colour that
// replaces the needle's or fill's colour (kNoColor: none); `stale`: the colour without a
// value; `background`: under a see-through dial.
struct ValueShapeColors {
    uint32_t alert = kNoColor;
    uint32_t stale = 0x424242;
    uint32_t background = 0x000000;
};
void valueShapes(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c,
                 const std::vector<GaugeZone>& zones, bool fresh, float fraction, const ValueShapeColors& vc,
                 std::vector<GaugeShape>& out);

// ---- the designs on a plate (gauge_plate.cpp) --------------------------------------------

// A value as such a design draws it. All places are fractions (0..1) of its scale.
struct GaugeValue {
    GaugeScale scale;
    std::vector<GaugeZone> zones;  // of its alerts
    float low = kZoneLow, high = kZoneHigh;  // Zones: where the middle zone begins and ends
    float middle = 0.5f;           // Middle: where the arc starts
    bool fresh = false;
    float fraction = 0;
    float peak = -1;               // its highest or lowest; -1: none
    float mark = -1;               // Limit: the RPM to stay under while the engine is cold; -1: it is not
    uint32_t color = kNoColor;     // of its meter instead of its own: an alert's
    // In a design with more than one value:
    bool used = true;              // false: nothing is chosen for this place
    uint32_t fill = 0xFFFFFF;      // its colour (designValueColor())
    uint32_t patch = kNoColor;     // an alert's colour behind its part of the plate

    static constexpr float kZoneLow = 7.0f / 27, kZoneHigh = 20.0f / 27;
};

// The static part, and what moves with the values (with the marks of their peaks).
void dialShapes(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c, const std::vector<GaugeValue>& values,
                std::vector<GaugeShape>& out);
void valueShapes(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c, const std::vector<GaugeValue>& values,
                 const ValueShapeColors& vc, std::vector<GaugeShape>& out);
// Where block `i` of `count` lies on the scale; each fills `share` of its room.
void blockPlace(int count, float share, int i, float& from, float& to);
// About how many pixels the end of the meter of value `index` travels over the whole scale.
float meterTravel(const GaugeGeometry& g, const GaugeLook& look, const GaugeValue& value, size_t index = 0);

// A line of text on a plate: in the middle at `x`, on `baseline`, `size` pixels to the em, or
// smaller to stay within `room`.
struct GaugeText {
    enum class What : uint8_t {
        Number,     // the value with its unit
        Label,      // what it is, or the text of its alert
        LabelUnit,  // the same with the unit: a gauge without digits
        Peak,       // "max 8120"; without a peak nothing
        // In a design with more than one value:
        Name,        // the label, without a unit: there is little room
        Plain,       // the number without its unit
        Degrees,     // the same, with the ring of a temperature: "88°"
        NumberUnit,  // "6100 rpm", or the label when it has no unit
        Line,        // "Oil 96 °C"
        LabelPeak,   // Label, with the peak behind it: it has no meter with a mark
        // Limit:
        ColdMax,     // "Cold, max 4000" while the engine is cold, otherwise Label
        ColdValue,   // "Oil T 48 °C", only then
    };
    What what = What::Number;
    uint8_t value = 0;  // which of the values
    float x = 0, baseline = 0, size = 0, room = 0;
    LookRole color = LookRole::Digits;
    bool own = false;       // in the colour of its value instead
    bool onPatch = true;    // an alert's colour behind the value is behind this text too
};
// The texts of a design; `digits`: with the numbers (WidgetStyle::Both).
std::vector<GaugeText> plateTexts(const GaugeGeometry& g, const GaugeLook& look, bool digits);

// The mark of the highest or the lowest value at `fraction` (0..1): a wedge that points inwards
// from the edge of the scale, or on a Ring or Segments a line across the band. With an edge in the
// colour behind it, so it shows on a zone and on the filled part too.
void peakShapes(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c, float fraction,
                uint32_t background, std::vector<GaugeShape>& out);

}  // namespace dash
