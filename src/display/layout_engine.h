#pragma once

#include <memory>
#include <string>
#include <vector>

#include "app/runtime.h"
#include "dashcore/alerts.h"
#include "dashcore/compositor.h"
#include "dashcore/layout.h"
#include "dashcore/shift_light.h"
#include "dashcore/value_smoother.h"
#include "backdrop.h"
#include "display_driver.h"
#include "net/wifi_manager.h"
#include "widgets/clock_widget.h"
#include "widgets/notice_widget.h"
#include "widgets/status_widget.h"
#include "widgets/value_widget.h"

// Draws the active page: picks its layout from the registry, assigns values to the slots,
// creates the shared widgets and keeps them up to date. Rebuilds itself when the profile
// or screen config changes, and moves the whole picture a few pixels now and then against
// AMOLED burn-in.
//
// The widgets draw what changed, each in its own sprite; the compositor puts the screen
// together from the page's background, the widgets in their order and the shift lights, and
// sends only what changed.
//
// A custom page (layout "custom") places its items itself, and may have a clock. Items may
// overlap: a later one lies on top, and what it does not cover shows the one below.
//
// The shift lights (display.json "shiftLight") are dots along the top edge, on every page,
// always in front of everything else.
//
// For a while after joining a network, a strip over the values shows the address of the web
// page there, or why joining did not work (net::notice()). Not while an alert flashes.
//
// A value whose place has the style "gauge" or "both" (a page's "styles", a custom item's
// "style") is an analog dial in the design of its look (a custom item's "look", otherwise
// display.json "gaugeLook"): its needle follows the raw reading every frame, its digits the
// averaged one, and the value's above/below alert limits colour its scale.
//
// A page's "background" may be a picture, a GIF or an animal (Backdrop). It moves under the
// widgets, which are not drawn again for it. A flash stops the animation; so does driving, when
// display.json "stillWhileDriving" asks for it.
class LayoutEngine {
public:
    static constexpr uint32_t kPeriodMs = 33;  // update() is called this often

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
    void buildCustom(const dash::PageConfig& page, int16_t dx, int16_t dy);
    const dash::Layout* buildLayout(const dash::PageConfig& page, int16_t dx, int16_t dy);
    void addItem(const dash::AssignedValue& a, const Rect& r, dash::WidgetKind kind, bool bar, float barMin,
                 float barMax, dash::WidgetStyle drawAs, const dash::GaugeLook* look = nullptr);
    void addShiftLights(int16_t dx, int16_t dy);
    bool needsRebuild(uint32_t nowMs);
    void updateValues(uint32_t nowMs, uint16_t behind, bool flashing);
    void updateStatus(uint32_t nowMs);
    void updateClock(uint16_t behind);
    void updateNotice(bool flashAlert);
    void updateShiftLights(uint32_t nowMs);
    void updateBackground(uint32_t nowMs, bool flash);

    DisplayDriver* display_ = nullptr;
    std::shared_ptr<const app::Runtime> rt_;
    uint32_t generation_ = 0;
    bool built_ = false;
    dash::Compositor compositor_;
    Backdrop backdrop_;
    uint16_t seeThrough_ = 0;      // what the widgets are filled with where the background shows
    std::vector<std::unique_ptr<Item>> items_;
    StatusWidget status_;
    ClockWidget clock_;
    NoticeWidget notice_;
    net::Notice noticeText_;
    uint32_t noticeNumber_ = 0;   // net::noticeNumber() of noticeText_
    std::vector<CanvasWidget*> widgets_;  // everything on the page, in drawing order
    std::vector<Rect> occupied_;   // their places without the pixel shift, for the animal
    bool clockSeconds_ = false;
    bool clockHour12_ = false;
    uint16_t clockColor_ = 0xFFFF;
    dash::ShiftLight shiftLight_;
    int rpmSlot_ = -1;             // catalog slot of the RPM channel, -1: no shift lights
    dash::AlertEvaluator alerts_;
    std::vector<int> alertSlots_;  // per display.json value: catalog slot, -1 without rules
    std::vector<Rect> changed_;    // by the background's animation
    int speedSlot_ = -1;           // catalog slots the animal reacts to, -1: none
    int moodRpmSlot_ = -1;
    uint32_t backgrounds_ = 0;     // app::requests.backgrounds when the page was built
    uint16_t statusText_ = 0xBDF7;
    size_t shiftIndex_ = 0;
    uint32_t lastShiftMs_ = 0;
};
