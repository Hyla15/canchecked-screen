#pragma once

#include <memory>
#include <string>
#include <vector>

#include "app/runtime.h"
#include "dashcore/alerts.h"
#include "dashcore/layout.h"
#include "dashcore/value_smoother.h"
#include "display_driver.h"
#include "widgets/clock_widget.h"
#include "widgets/status_widget.h"
#include "widgets/value_widget.h"

// Draws the active page: picks its layout from the registry, assigns values to the slots,
// creates the shared widgets and keeps them up to date. Rebuilds itself when the profile
// or screen config changes, and moves the whole picture a few pixels now and then against
// AMOLED burn-in.
//
// A custom page (layout "custom") places its items itself, and may have a clock. Items that
// overlap form a group with one canvas: when one of them changes, all of them are drawn into the canvas
// in their order (later on top, backgrounds see-through) and the canvas is pushed.
class LayoutEngine {
public:
    bool begin(DisplayDriver& display);
    void update(uint32_t nowMs);

    // Builds everything again on the next update (after a rotation change).
    void invalidate() { built_ = false; }
    // Knob click: stops the flashing of the active alerts. Returns how many.
    size_t acknowledgeAlerts() { return alerts_.acknowledge(); }

private:
    struct Group;

    struct Item {
        ValueWidget widget;
        dash::ValueSmoother smoother;  // display.json "refresh"; the big value is never slowed
        size_t slot = 0;
        int screenValue = -1;     // index in display.json "values" (alert rules), -1: none
        uint16_t baseValue = 0;   // number colour without an alert
        std::string label;
        std::string unit;
        std::string sample;
        Group* group = nullptr;   // shares a canvas with the items it overlaps
    };

    struct Group {
        lgfx::LGFX_Sprite canvas;
        Rect area;
        std::vector<int> members;  // in drawing order: index in items_, kStatusMember, kClockMember
        bool dirty = true;
    };

    static constexpr int kStatusMember = -1;
    static constexpr int kClockMember = -2;

    void rebuild();
    bool buildCustom(const dash::PageConfig& page, int16_t dx, int16_t dy);
    Item* addItem(const dash::AssignedValue& a, const Rect& r, dash::WidgetKind kind, bool bar,
                  float barMin, float barMax);
    void drawGroups();
    void updateStatus(uint32_t nowMs, bool force);
    void updateClock(bool force);

    DisplayDriver* display_ = nullptr;
    std::shared_ptr<const app::Runtime> rt_;
    uint32_t generation_ = 0;
    bool built_ = false;
    const dash::Layout* layout_ = nullptr;
    std::vector<std::unique_ptr<Item>> items_;
    std::vector<std::unique_ptr<Group>> groups_;
    StatusWidget status_;
    Group* statusGroup_ = nullptr;
    ClockWidget clock_;
    Group* clockGroup_ = nullptr;
    bool clockSeconds_ = false;
    bool clockHour12_ = false;
    uint16_t clockColor_ = 0xFFFF;
    dash::AlertEvaluator alerts_;
    std::vector<int> alertSlots_;  // per display.json value: catalog slot, -1 without rules
    uint16_t themeBg_ = 0;
    uint16_t shownBg_ = 0;         // what the screen background is now (flash on or off)
    uint16_t statusText_ = 0xBDF7;
    size_t shiftIndex_ = 0;
    uint32_t lastShiftMs_ = 0;
};
