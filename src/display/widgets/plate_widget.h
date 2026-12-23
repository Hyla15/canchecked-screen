#pragma once

#include <utility>
#include <vector>

#include "dashcore/plate_gauge.h"
#include "scene_widget.h"

// A gauge on a round plate, with one value or more (the designs from GaugeDesign::Zones on). What
// it shows is worked out by dash::PlateGauge.
class PlateWidget : public SceneWidget {
public:
    PlateWidget() : SceneWidget(gauge_) {}
    // Before addTo(). False when there is no room for the gauge at `area`.
    bool setup(DisplayDriver* display, const Rect& area, dash::WidgetStyle style, const dash::GaugeLook& look, const dash::Theme& theme,
               std::vector<dash::PlateValue> values) {
        place(display, area);
        return !area_.empty() && gauge_.configure(area_.w, area_.h, style, look, theme, std::move(values));
    }

    // `now`: one per value.
    void update(const std::vector<dash::PlateReading>& now, const dash::Behind& behind) {
        if (allocated_) drawContent(gauge_.update(now, behind));
    }

private:
    dash::PlateGauge gauge_;
};
