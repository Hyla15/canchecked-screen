#pragma once

#include <memory>
#include <string>
#include <vector>

#include "app/runtime.h"
#include "dashcore/alerts.h"
#include "dashcore/layout.h"
#include "dashcore/value_smoother.h"
#include "display_driver.h"
#include "widgets/status_widget.h"
#include "widgets/value_widget.h"

// Draws the active page: picks its layout from the registry, assigns values to the slots,
// creates the shared widgets and keeps them up to date. Rebuilds itself when the profile
// or screen config changes, and moves the whole picture a few pixels now and then against
// AMOLED burn-in.
class LayoutEngine {
public:
    bool begin(DisplayDriver& display);
    void update(uint32_t nowMs);

    // Builds everything again on the next update (after a rotation change).
    void invalidate() { built_ = false; }
    // Knob click: stops the flashing of the active alerts. Returns how many.
    size_t acknowledgeAlerts() { return alerts_.acknowledge(); }

private:
    struct Item {
        ValueWidget widget;
        dash::ValueSmoother smoother;  // display.json "refresh"; the big value is never slowed
        size_t slot = 0;
        int screenValue = -1;     // index in display.json "values" (alert rules), -1: none
        uint16_t baseValue = 0;   // number colour without an alert
        std::string label;
        std::string unit;
        std::string sample;
    };

    void rebuild();
    void updateStatus(uint32_t nowMs, bool force);

    DisplayDriver* display_ = nullptr;
    std::shared_ptr<const app::Runtime> rt_;
    uint32_t generation_ = 0;
    bool built_ = false;
    const dash::Layout* layout_ = nullptr;
    std::vector<std::unique_ptr<Item>> items_;
    StatusWidget status_;
    dash::AlertEvaluator alerts_;
    std::vector<int> alertSlots_;  // per display.json value: catalog slot, -1 without rules
    uint16_t themeBg_ = 0;
    uint16_t shownBg_ = 0;         // what the screen background is now (flash on or off)
    uint16_t statusText_ = 0xBDF7;
    size_t shiftIndex_ = 0;
    uint32_t lastShiftMs_ = 0;
};
