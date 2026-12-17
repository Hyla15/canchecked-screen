#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gauge.h"
#include "gauge_look.h"
#include "screen_config.h"

// The look of a gauge: its design (Classic, Sport, Ring, Segments, Vintage), options and
// colours, as display.json stores it (an item's "look", the root's "gaugeLook"), and the
// shapes each design draws. Pure data and geometry, tested on the host; the screen draws
// the shapes with LovyanGFX (src/display/widgets/value_widget_gauge.cpp) and the web page has
// the same rules in web/js/model/gauge_design.js for its previews (test/js/gauge.test.mjs
// compares the defaults).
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
//         round ends
//   Disc: a filled circle at (x, y) with radius r; hole: the hub's hole
//   Line: a wedge from (x, y) to (x1, y1), t0/t1 half its width at each end
//   Rect: x, y, w, h
//   Num:  a scale number centred at angle a, its middle `rIn - 0.85 x font height` from the
//         centre, `size` pixels high
//   Text: centred at (x, y), `size` pixels high
struct GaugeShape {
    enum class Kind : uint8_t { Arc, Disc, Line, Rect, Num, Text };
    Kind kind = Kind::Disc;
    bool cap0 = false, cap1 = false;
    bool hole = false;
    GaugeFont font = GaugeFont::Sans;
    int16_t block = -1;  // Segments: the block's index
    float r0 = 0, r1 = 0, a0 = 0, a1 = 0;
    float x = 0, y = 0, r = 0;
    float x1 = 0, y1 = 0, t0 = 0, t1 = 0;
    float w = 0, h = 0;
    float a = 0, rIn = 0, size = 0;
    uint32_t color = 0;
    std::string text;
};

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

// The mark of the highest or the lowest value at `fraction` (0..1): a wedge that points inwards
// from the edge of the scale, or on a Ring or Segments a line across the band. With an edge in the
// colour behind it, so it shows on a zone and on the filled part too.
void peakShapes(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c, float fraction,
                uint32_t background, std::vector<GaugeShape>& out);

}  // namespace dash
