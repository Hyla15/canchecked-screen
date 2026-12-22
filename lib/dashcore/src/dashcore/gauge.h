#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "channels.h"
#include "gauge_look.h"
#include "screen_config.h"
#include "value_catalog.h"
#include "viewport.h"
#include "widget_style.h"

// Analog gauges: where the dial goes in a widget's area, the round tick values of its
// scale, the needle's angle and the coloured stretches from alert rules. Pure geometry,
// shared by the screen (src/display/widgets/value_widget) and tested on the host; the web
// page has the same rules in web/js/model/gauge.js for its previews.
//
// Angles are in degrees as LovyanGFX draws arcs: 0 points right and they grow clockwise
// (the y axis points down).

namespace dash {

struct GaugeScale {
    float min = 0.0f;
    float max = 100.0f;

    bool operator==(const GaugeScale& o) const { return min == o.min && max == o.max; }
};

// The scale a channel's gauge starts with: what a running engine shows (0-8000 rpm,
// 40-120 °C coolant), narrower than its plausible range. False for a channel without one
// (the protection bit mask).
bool defaultGaugeScale(Channel ch, GaugeScale& out);

// Where the arc of the design Middle starts for a value without a choice, in its own unit: what
// the mixture should be, for the AFR and lambda, and 0 for a difference or a G-force with two
// directions; false: the middle of the scale.
bool defaultGaugeMiddle(const ValueSource& source, float& out);

// Default scale of a value: the channel's (or its own, of one that does not come from the CAN bus),
// else its plausible range, else 0-100.
GaugeScale defaultGaugeScale(const CatalogEntry& e);

// The scale of a value with the display.json overrides ("gaugeMin", "gaugeMax") applied;
// an override that would make the scale end at or below its start is ignored. In another unit
// (`in`) its ends become round numbers: 0-1200 kPa is 0-180 psi, not 174. An override that is
// a short number in that unit stays as it is: someone typed it.
GaugeScale gaugeScaleFor(const CatalogEntry& e, const ScreenValue* overrides, const ShownUnitInfo* in = nullptr);

constexpr float kGaugeMinRadius = 24.0f;  // a smaller Classic dial is drawn as a number instead

struct GaugeGeometry {
    float cx = 0, cy = 0;  // centre of the dial, relative to the widget's top-left corner
    float r = 0;           // outer radius of the scale
    float start = 0;       // angle of the start of the scale
    float sweep = 0;       // degrees clockwise from the start to the end of the scale
    bool half = false;     // a 180° dial with the text under it
    float bottom = 0;      // how far below the centre the dial's own drawing reaches (x r)
    Rect number;           // style Both: the digits and unit, relative to the widget
    Rect label;            // the label (style Gauge: label and unit). On a plate: plateTexts()
    GaugeDesign design = GaugeDesign::Classic;
    float minRadius = kGaugeMinRadius;

    bool valid() const { return r >= minRadius; }
};

// Places the dial in a widget of w x h pixels: a 270° dial open at the bottom (the text
// goes in the opening; 240° ends higher), or in a wide area a 180° dial with the text under
// it, whichever is larger (Auto), or the arc asked for. A dial whose whole circle fits sits
// in the middle, so a square area on a round screen gets a dial that follows the screen's
// edge. A design on a plate is always round, and as large as the area allows; its arc is only
// how much of that the scale takes. Without a design: Classic, Auto.
GaugeGeometry gaugeGeometry(int16_t w, int16_t h, WidgetStyle style);
GaugeGeometry gaugeGeometry(int16_t w, int16_t h, WidgetStyle style, GaugeDesign design, GaugeArc arc);

// Where `value` sits on the scale, 0..1 (clamped).
float gaugeFraction(float value, const GaugeScale& scale);
float gaugeAngle(const GaugeGeometry& g, float fraction);
// The point `radius` pixels from the centre in direction `angle`.
void gaugePoint(const GaugeGeometry& g, float angle, float radius, float& x, float& y);

// How many major intervals a dial of radius r has room for, and whether its ticks get numbers.
int gaugeMaxIntervals(float r);
bool gaugeTickLabels(float r);

struct GaugeTicks {
    double first = 0;    // value of the first major tick
    double step = 0;     // between major ticks
    int majors = 0;      // number of major ticks; 0: none
    int minors = 1;      // intervals between two major ticks (1: no minor ticks)
    double divisor = 1;  // tick numbers show value / divisor: 0..8 on a 0-8000 rpm dial
    int decimals = 0;    // decimals of the tick numbers
};

// Round tick values: steps of 1, 2, 2.5 or 5 x 10^n, at most `maxIntervals` of them
// between the ends of the scale; a step that divides the scale evenly is preferred.
GaugeTicks gaugeTicks(const GaugeScale& scale, int maxIntervals);
// Text of the tick at `value`, e.g. "2", "0.9", "-10".
std::string gaugeTickText(const GaugeTicks& t, double value);

struct GaugeZone {
    float from = 0;      // fractions 0..1 of the scale
    float to = 0;
    uint32_t color = 0;  // 0xRRGGBB
};

// Coloured stretches of the scale from a value's alert rules: "above" from the limit to
// the end, "below" from the start to the limit, in the rule's colour. Bit rules have none.
// `shown`: from the rules' unit to that of the scale.
std::vector<GaugeZone> gaugeZones(const std::vector<AlertRule>& rules, const GaugeScale& scale,
                                  const Conversion& shown = {});

}  // namespace dash
