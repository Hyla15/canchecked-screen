#pragma once

#include "dashcore/g_meter.h"
#include "scene_widget.h"

// The G-meter of a page. What it shows is worked out by dash::GMeter.
class GMeterWidget : public SceneWidget {
public:
    GMeterWidget() : SceneWidget(meter_) {}
    // Before addTo(). False when there is no room for it at `area`.
    bool setup(DisplayDriver* display, const Rect& area, const dash::GaugeLook& look, const dash::Theme& theme,
               const dash::GMeterOptions& options, const dash::ValueDisplay& total) {
        place(display, area);
        return !area_.empty() && meter_.configure(area_.w, area_.h, look, theme, options, total);
    }

    void update(const dash::GMeter::Reading& now, const dash::Behind& behind, uint32_t nowMs) {
        if (allocated_) drawContent(meter_.update(now, behind, nowMs));
    }

private:
    dash::GMeter meter_;
};
