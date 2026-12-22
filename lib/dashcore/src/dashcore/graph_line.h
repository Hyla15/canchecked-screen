#pragma once

#include <cstddef>
#include <cstdint>

#include "gauge_paint.h"
#include "graph_log.h"

// The line of a graph in the pixels of its widget. It is drawn with a round pen, from the lowest to the
// highest of each column to those of the next one; without data there is a gap. A graph that moves up is
// drawn again only where that makes a difference: a line that is level stays as it is.

namespace dash {

class GraphLine : public PlateLayer {
public:
    // The edges of the line in one column of pixels.
    struct Edge {
        int16_t top, bottom;           // in kSteps of a pixel; top >= bottom: nothing
        uint16_t topPace, bottomPace;  // how fast each goes from nothing to all of a pixel
        bool operator==(const Edge& o) const { return top == o.top && bottom == o.bottom && topPace == o.topPace && bottomPace == o.bottomPace; }
        bool none() const { return top >= bottom; }
    };
    static constexpr int kSteps = 32;
    // `memory` holds this many.
    static size_t edges(const Rect& plot) { return 2 * size_t(plot.w); }

    // In `plot` of the widget, `columnPx` for each column of the log; the line is 2 x `half` thick.
    void configure(const Rect& plot, int columnPx, float half, Edge* memory);
    void setColor(uint16_t color);
    // The log as it is now: a value v is at (v * perUnit + from) of the height of the plot, and stays in it.
    void set(const GraphLog& log, float perUnit, float from);

    void begin(const PlateCanvas& canvas) override;
    void takeChanges(AreaGrid& grid) override;
    void paintRow(int y, int x0, int x1, uint16_t* row) const override;

private:
    static constexpr int kMostHalf = 16;

    void put(uint16_t& px, const Edge& e, int y) const;

    Rect plot_;
    int columnPx_ = 1;
    float half_ = 1;
    Edge* edges_ = nullptr;  // as they are, and after those as they were drawn
    uint16_t color_ = 0;
    bool colorChanged_ = false;
    float pen_[2 * kMostHalf + 1] = {};  // how far the pen reaches above and below its middle
    int reach_ = 0;                      // and to the sides, in whole pixels
    // From the panel to the widget.
    bool turned_ = false;  // a row of the panel is a column of the widget
    int fromX_ = 0, fromY_ = 0, stepX_ = 1, stepY_ = 1;
};

}  // namespace dash
