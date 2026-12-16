#pragma once

#include <memory>
#include <string>
#include <vector>

#include "app/runtime.h"
#include "dashcore/alerts.h"
#include "dashcore/layout.h"
#include "dashcore/shift_light.h"
#include "dashcore/value_smoother.h"
#include "backdrop.h"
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
//
// The shift lights (display.json "shiftLight") are dots along the top edge, on every page.
// A dot that overlaps a widget joins its group and is drawn on top of it; a dot that is off
// draws nothing, so it hides nothing.
//
// A value whose place has the style "gauge" or "both" (a page's "styles", a custom item's
// "style") is an analog dial in the design of its look (a custom item's "look", otherwise
// display.json "gaugeLook"): its needle follows the raw reading every frame, its digits the
// averaged one, and the value's above/below alert limits colour its scale.
//
// A page's "background" may be a picture, a GIF or an animal (Backdrop): every widget then
// draws the piece of it that lies behind it. When the backdrop changes (a GIF frame, the
// animal's step), the changed areas are sent again with whatever lies on top of them, in
// bands, within a few milliseconds per frame; values always come first: when time is short
// the animation waits and skips steps, the needles and numbers never do. A flash stops the
// animation; so does driving, when display.json "stillWhileDriving" asks for it.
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
        std::vector<int> members;  // in drawing order: index in items_, or a member constant
        bool dirty = true;
        Rect dirtyArea;            // what changed (screen coordinates); empty: all of it
        // The background with the dials of its gauges, when nothing is drawn under a gauge:
        // a redraw then copies it and draws only what moves (needles, digits, dots) on top.
        lgfx::LGFX_Sprite base;
        bool baseOk = false;
    };

    // Something that draws into a sprite of its own (or a group's canvas), for sending the
    // backdrop's changes with it on top.
    struct Layer {
        Rect area;            // what its sprite covers on the screen
        int member = 0;       // a member (see widgetOf()); with a group: none
        Group* group = nullptr;
    };

    struct Dot {
        Rect area;                 // shiftDotRect, shifted with the picture
        int16_t cx = 0, cy = 0;    // centre, relative to `area`
        int16_t r = 0;
        uint16_t color = 0;
        bool lit = false;
        Group* group = nullptr;
    };

    // What is drawn on a page, in drawing order (`members_`, a group's members): an index in
    // items_, the status line, the clock, or a shift-light dot.
    static constexpr int kStatusMember = -1;
    static constexpr int kClockMember = -2;
    static constexpr int kFirstDotMember = -10;  // dot i is kFirstDotMember - i
    static bool isDot(int member) { return member <= kFirstDotMember; }
    static size_t dotIndex(int member) { return size_t(kFirstDotMember - member); }
    // A member's widget (nullptr for a dot), its value widget (nullptr unless it is a value),
    // the group it shares a canvas with (nullptr: none) and where it is on the screen.
    CanvasWidget* widgetOf(int member);
    ValueWidget* valueOf(int member) { return member >= 0 ? &items_[size_t(member)]->widget : nullptr; }
    Group*& groupOf(int member);
    Rect areaOf(int member);

    void rebuild();
    void buildCustom(const dash::PageConfig& page, int16_t dx, int16_t dy, std::vector<Rect>& rects,
                     std::vector<int>& members);
    const dash::Layout* buildLayout(const dash::PageConfig& page, int16_t dx, int16_t dy, std::vector<Rect>& rects,
                                    std::vector<int>& members);
    void addShiftLights(int16_t dx, int16_t dy, std::vector<Rect>& rects, std::vector<int>& members);
    bool compose(const std::vector<Rect>& rects, const std::vector<int>& members);
    Item* addItem(const dash::AssignedValue& a, const Rect& r, dash::WidgetKind kind, bool bar,
                  float barMin, float barMax, dash::WidgetStyle drawAs, const dash::GaugeLook* look = nullptr);
    void drawGroups();
    // Draws the group's members again, only in `part` (screen coordinates; empty: all), and
    // sends that part when `push`. `newBackground`: where the backdrop changed under it.
    void drawGroup(Group& g, bool push, const Rect& part = Rect{}, const Rect& newBackground = Rect{});
    void keepDials(Group& g);
    static void markDirty(Group& g, const Rect& changed);
    void buildLayers();
    void animate(uint32_t nowMs, bool flash);
    void sendBand(const Rect& band, bool layers);
    void paintWholeBackdrop();
    void setupBackground(const dash::PageBackground& b, int16_t dx, int16_t dy);
    Fill pageFill() const { return backdrop_.active() ? Fill{&backdrop_, backdrop_.color()} : Fill{nullptr, themeBg_}; }
    void showFill(const Fill& fill);
    lgfx::LGFX_Sprite* layerSprite(const Layer& l);
    void updateStatus(uint32_t nowMs, bool force);
    void updateClock(bool force);
    void updateShiftLights(uint32_t nowMs, bool force);
    void paintLoneDot(const Dot& d);

    DisplayDriver* display_ = nullptr;
    std::shared_ptr<const app::Runtime> rt_;
    uint32_t generation_ = 0;
    bool built_ = false;
    std::vector<std::unique_ptr<Item>> items_;
    std::vector<std::unique_ptr<Group>> groups_;
    std::vector<int> members_;     // everything drawn on the page, in drawing order
    StatusWidget status_;
    Group* statusGroup_ = nullptr;
    ClockWidget clock_;
    Group* clockGroup_ = nullptr;
    bool clockSeconds_ = false;
    bool clockHour12_ = false;
    uint16_t clockColor_ = 0xFFFF;
    dash::ShiftLight shiftLight_;
    int rpmSlot_ = -1;             // catalog slot of the RPM channel, -1: no shift lights
    std::vector<Dot> dots_;
    lgfx::LGFX_Sprite dotSprite_;  // draws the dots that overlap nothing, one at a time
    bool dotSpriteOk_ = false;
    dash::AlertEvaluator alerts_;
    std::vector<int> alertSlots_;  // per display.json value: catalog slot, -1 without rules
    uint16_t themeBg_ = 0;         // the theme's background colour
    Fill shownFill_;               // what the screen background is now (backdrop, colour, flash)
    Backdrop backdrop_;
    std::vector<Layer> layers_;
    std::vector<Rect> occupied_;   // the items' places without the pixel shift, for the animal
    std::vector<Rect> pending_;    // changed areas of the backdrop still to send
    uint32_t frameStartUs_ = 0;    // when this update began
    uint32_t bandUs_[2] = {};      // what a band has taken lately: without, with values over it
    uint8_t bandless_ = 0;         // updates in a row that sent no band
    lgfx::LGFX_Sprite tile_;       // one band of the screen, for sending them
    int16_t tileRows_ = 0;
    int speedSlot_ = -1;           // catalog slots the animal reacts to, -1: none
    int moodRpmSlot_ = -1;
    uint32_t backgrounds_ = 0;     // app::requests.backgrounds when the page was built
    uint16_t statusText_ = 0xBDF7;
    size_t shiftIndex_ = 0;
    uint32_t lastShiftMs_ = 0;
};
