#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "custom_layout.h"
#include "gauge_design.h"
#include "gradient.h"
#include "graph_line.h"
#include "graph_log.h"
#include "plate_gauge.h"

// A graph of a value over the last seconds (docs/gauge-designs.svg, number 3): on a round plate or a
// rectangular one, with the number, a dashed line to compare with and what it is. The web page draws the
// same with web/js/model/graph.js (test/fixtures/panels.json).

namespace dash {

// Where everything goes, in pixels of the widget.
struct GraphPlace {
    GaugeGeometry plate;     // its middle, and the size of a unit of the design (plate_pen.h)
    float halfW = 0, halfH = 0;  // of a rectangular plate; 0: round
    Rect plot;
    int16_t columnPx = 0;    // a column of the graph is this wide
    size_t columns = 0;
    float half = 0;          // half the thickness of the line
    GaugeText number, label;

    bool valid() const { return columns > 0; }
};
GraphPlace graphPlace(int16_t w, int16_t h, const GraphOptions& o, const GaugeLook& look);

void graphDial(const GraphPlace& p, const LookColors& c, std::vector<GaugeShape>& out);
// The dashed line at `fraction` of the height of the plot.
void graphHelp(const GraphPlace& p, const LookColors& c, float fraction, std::vector<GaugeShape>& out);

class Graph : public PlateContent {
public:
    struct Reading {
        PlateReading value;
        ValueReading help;  // of the other value, in its own unit
    };

    // In w x h pixels, with room for GraphLine::edges() in `memory`. False without room for it.
    bool configure(const GraphPlace& place, const GaugeLook& look, const Theme& theme, const GraphOptions& options, const ValueDisplay& display,
                   const ValueGradient& gradient, GraphLine::Edge* memory);
    // Takes what it is now, over `behind`, and `log` when that moved up. True when the plate looks different.
    bool update(const Reading& now, const GraphLog& log, const Behind& behind);

    void dial(std::vector<GaugeShape>& out) const override { graphDial(place_, shownColors_, out); }
    void moving(std::vector<GaugeShape>& out) const override;
    void texts(TextPainter& painter, std::vector<PlacedText>& out) const override;
    PlateVeil face() const override { return face_; }
    PlateVeil track() const override { return {}; }
    void usedColors(std::vector<uint32_t>& out) const override;

    PlateLayer& line() { return line_; }
    const GaugeScale& scale() const { return scale_; }

private:
    bool setScale(const GraphLog& log, bool moved);

    GaugeLook look_;
    LookColors colors_, shownColors_;
    GraphOptions options_;
    GraphPlace place_;
    ValueDisplay display_;
    ValueGradient gradient_;
    GraphLine line_;
    Behind behind_;
    PlateVeil face_;

    uint32_t moves_ = 0;     // of the log, as drawn
    bool drawn_ = false;
    GaugeScale scale_;       // in the unit that is shown
    float help_ = NAN;       // too
    PlateReading now_;
    bool onFace_ = false;
};

}  // namespace dash
