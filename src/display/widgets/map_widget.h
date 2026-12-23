#pragma once

#include "dashcore/map_panel.h"
#include "scene_widget.h"

// A correction map of a page. How it looks is worked out by dash::MapPanel, from a map that goes on without it
// (app/maps.h).
class MapWidget : public SceneWidget {
public:
    MapWidget() : SceneWidget(panel_, &panel_.grid()) {}
    // Before addTo(). False when there is no room for it at `area`.
    bool setup(DisplayDriver* display, const Rect& area, const dash::GaugeLook& look, const dash::Theme& theme, const dash::MapOptions& options,
               const dash::ValueDisplay& across, const dash::ValueDisplay& up, const dash::ValueDisplay& measured) {
        place(display, area);
        return !area_.empty() && panel_.configure(area_.w, area_.h, look, theme, options, across, up, measured);
    }

    // Takes what the map has now; redraw() then does the work, when nobody has to wait for the map.
    void take(const dash::CorrectionMap& map, double x, double y, const dash::Behind& behind) {
        other_ = panel_.update(map, x, y, behind) || other_;
        there_ = true;
    }
    void redraw() {
        if (!allocated_ || !there_) return;
        drawContent(other_);
        other_ = false;
    }

private:
    dash::MapPanel panel_;
    bool other_ = false, there_ = false;
};
