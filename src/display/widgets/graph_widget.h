#pragma once

#include "app/psram.h"
#include "dashcore/graph.h"
#include "scene_widget.h"

// A graph of a page. What it shows is worked out by dash::Graph, from a log that goes on without it.
class GraphWidget : public SceneWidget {
public:
    GraphWidget() : SceneWidget(graph_, &graph_.line()) {}
    // Before addTo(). False when there is no room for it at `area`, or no memory.
    bool setup(DisplayDriver* display, const Rect& area, const dash::GraphPlace& at, const dash::GaugeLook& look, const dash::Theme& theme,
               const dash::GraphOptions& options, const dash::ValueDisplay& value, const dash::ValueGradient& gradient) {
        place(display, area);
        if (area_.empty() || !at.valid()) return false;
        edges_ = psram::alloc<dash::GraphLine::Edge>(dash::GraphLine::edges(at.plot));
        return graph_.configure(at, look, theme, options, value, gradient, edges_.get());
    }

    void update(const dash::Graph::Reading& now, const dash::GraphLog& log, const dash::Behind& behind) {
        if (allocated_) drawContent(graph_.update(now, log, behind));
    }

private:
    psram::Ptr<dash::GraphLine::Edge> edges_;
    dash::Graph graph_;
};
