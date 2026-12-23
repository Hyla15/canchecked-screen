#pragma once

#include <memory>
#include <string>
#include <vector>

#include "app/runtime.h"
#include "dashcore/alerts.h"
#include "dashcore/cold_engine.h"
#include "dashcore/compositor.h"
#include "dashcore/frame_pace.h"
#include "dashcore/hot_dimmer.h"
#include "dashcore/layout.h"
#include "dashcore/needle_sweep.h"
#include "dashcore/page_rules.h"
#include "dashcore/peaks.h"
#include "dashcore/shift_light.h"
#include "dashcore/signal_watch.h"
#include "dashcore/value_glide.h"
#include "dashcore/value_smoother.h"
#include "backdrop.h"
#include "display_driver.h"
#include "item_pictures.h"
#include "second_core.h"
#include "widgets/alert_strip_widget.h"
#include "widgets/art_widget.h"
#include "widgets/clock_widget.h"
#include "widgets/g_meter_widget.h"
#include "widgets/graph_widget.h"
#include "widgets/line_widget.h"
#include "widgets/map_widget.h"
#include "widgets/plate_widget.h"
#include "widgets/record_sign.h"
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
// A custom page (layout "custom") places its items itself, and may have a clock, dividing
// lines, texts, icons and pictures (ArtWidget). Items may overlap: a later one lies on top, and what it does not cover shows the one
// below.
//
// The shift lights (display.json "shiftLight") are dots or a band along the edge (or a part of
// it), on every page, always in front of everything else. While the engine is cold (display.json
// "coldEngine") they have another colour and come on at a lower RPM; a gauge with the design Limit marks it.
//
// An alert of a value that the page does not have shows in a strip over the lowest values
// (AlertStripWidget), as long as it is on. An alert can also be only for the pages with its value.
// A signal that is gone while the engine runs is an alert too (display.json "signalLostAlert"), and
// so is a bus where nothing comes in any more, which shows in the strip on every page. When there is no
// such alert, the strip says what is wrong with the dashboard itself (app::Runtime::notice).
//
// A small red dot at the bottom (RecordSign) says that a log is recorded (app/logs.h). Every alert that begins is a mark in the logs.
//
// A value whose place has the style "gauge" or "both" (a page's "styles", a custom item's
// "style") is an analog dial in the design of its look (a custom item's "look", otherwise
// display.json "gaugeLook"): its needle follows the raw reading every frame, its digits the
// averaged one, and the value's above/below alert limits colour its scale. The designs on a round
// plate have a widget of their own (PlateWidget), and so have the G-meter (GMeterWidget),
// a graph (GraphWidget) and a correction map (MapWidget, app/maps.h).
//
// An alert can colour the whole screen, flashing or for as long as it is on: that colour takes
// the place of the page's background.
//
// A page's "background" may be a picture, a GIF or an animal (Backdrop). It moves under the
// widgets, which are not drawn again for it. Such an alert stops the animation; so does driving,
// when display.json "stillWhileDriving" asks for it.
class LayoutEngine {
public:
    bool begin(DisplayDriver& display);
    // Called every `periodMs`, which may change from one time to the next (dash::FramePace).
    void update(uint32_t nowMs, uint32_t periodMs);
    // Goes up with every other page and all new settings: what the page before it could keep up says nothing then.
    uint32_t pagesShown() const { return pagesShown_; }
    // Shows `text` in the strip for a moment: what a finger or a button has just done. An alert that begins goes first.
    void say(const std::string& text, uint32_t nowMs);

    // Lets the needles swing once, from the next update on (display.json "startup".sweep). An alert or
    // another page ends that at once.
    void sweepNeedles();
    // Builds everything again on the next update (after a rotation change).
    void invalidate() {
        built_ = false;
        sweep_.stop();
    }
    // Knob click: takes the active alerts off the whole screen. Returns how many.
    size_t acknowledgeAlerts() { return alerts_.acknowledge(); }
    // And without any: the highest and lowest values start again. Returns how many.
    size_t clearPeaks() { return peaks_.clear() + motionPeaks_.clear(); }

private:
    // A value on the page: where it comes from, and what is shown of it.
    struct Source {
        dash::ValueSmoother smoother;  // display.json "refresh"; the big value is never slowed
        dash::ValueGlide glide;        // of what points
        size_t slot = 0;
        int screenValue = -1;     // index in display.json "values" (alert rules), -1: none
        dash::ValueDisplay display;  // label, unit and how a reading becomes what it shows
        dash::ValueGradient gradient;  // in that unit
        float rest = 0;           // where its meter is empty, on its scale (0..1)
    };
    struct Item : Source, psram::NotInPsram {
        ValueWidget widget;
        uint16_t baseValue = 0;   // number colour without an alert
        dash::PlateReading now;
    };
    // A gauge on a plate, with one value or more.
    struct PlateSource : Source {
        size_t place = 0;  // of the design's values
    };
    struct Plate : psram::NotInPsram {
        PlateWidget widget;
        std::vector<PlateSource> sources;     // of the places that have one
        std::vector<dash::PlateReading> now;  // by place
    };
    struct Meter : psram::NotInPsram {
        GMeterWidget widget;
        Source total;
    };
    // What a graph remembers, for every graph of every page: it goes on while another page is up.
    struct GraphMemory {
        std::string key;
        uint8_t seconds = 0;
        int slot = -1;
        psram::Ptr<dash::GraphColumn> columns;
        dash::GraphLog log;
    };
    struct GraphItem : psram::NotInPsram {
        GraphWidget widget;
        Source value;
        int helpSlot = -1;
        const GraphMemory* memory = nullptr;
    };
    struct MapItem : psram::NotInPsram {
        MapWidget widget;
        std::string key;  // of the map (dash::MapMeasures)
    };

    void rebuild();
    void buildCustom(const dash::PageConfig& page, int16_t dx, int16_t dy);
    const dash::Layout* buildLayout(const dash::PageConfig& page, int16_t dx, int16_t dy);
    // Adds a value at `r`, drawn as `how` says (its key and rect are not looked at).
    void addItem(const dash::AssignedValue& a, const Rect& r, const dash::CustomItem& how);
    bool addPlate(const dash::AssignedValue& a, const Rect& r, const dash::CustomItem& how, const dash::GaugeLook& look);
    void addGMeter(const Rect& r, const dash::CustomItem& how);
    void addGraph(const dash::AssignedValue& a, const Rect& r, const dash::CustomItem& how);
    void addMap(const Rect& r, const dash::CustomItem& how);
    void configureGraphs();
    using GraphMemories = std::vector<std::unique_ptr<GraphMemory>>;
    static GraphMemories::iterator findGraph(GraphMemories& in, const dash::CustomItem& item, size_t columns);
    Source sourceFor(const dash::AssignedValue& a, bool big, const dash::GaugePart* part = nullptr) const;
    std::vector<dash::GaugeZone> zonesOf(const Source& s) const;
    const char* peakWordOf(const Source& s) const;
    void addShiftLights(int16_t dx, int16_t dy);
    void configureCold();
    bool needsRebuild(uint32_t nowMs);
    const dash::PageConfig& pageNow() const { return rt_->screen.pages[shownPage_]; }
    const dash::Theme& theme() const { return rt_->screen.themeOf(pageNow()); }
    void configureRules(uint32_t nowMs);
    bool followRules(uint32_t nowMs);
    dash::Behind showAlertColor(uint32_t nowMs, bool& animationWaits);
    void updateAlerts(uint32_t nowMs);
    void updateValues(uint32_t nowMs, const dash::Behind& behind);
    dash::PlateReading readingOf(Source& s, uint32_t nowMs);
    dash::ValueReading motionNow(dash::Motion m, uint32_t nowMs) const;
    void updateStatus(uint32_t nowMs, const dash::Behind& behind);
    void updateClock(const dash::Behind& behind);
    void updateAlertStrip(uint32_t nowMs, const dash::Behind& behind);
    void markAlerts(uint32_t nowMs);
    void updateRecordSign();
    void updateCold(uint32_t nowMs);
    void updateShiftLights(uint32_t nowMs);
    void updateBackground(uint32_t nowMs, uint32_t periodMs, bool waits);

    DisplayDriver* display_ = nullptr;
    std::shared_ptr<const app::Runtime> rt_;
    uint32_t generation_ = 0;
    uint32_t pagesShown_ = 0;
    dash::HotNotice hotNotice_;  // in the strip
    bool built_ = false;
    SecondCore help_;
    dash::Compositor compositor_;
    Backdrop backdrop_;
    bool backdropIn_ = false;      // its first frame came in late: the page is built again
    dash::Behind page_;            // the backdrop, as the alerts see it
    uint16_t seeThrough_ = 0;      // what the widgets are filled with where the background shows
    std::vector<std::unique_ptr<Item>> items_;
    std::vector<std::unique_ptr<Plate>> plates_;
    std::vector<std::unique_ptr<Meter>> meters_;
    std::vector<std::unique_ptr<GraphItem>> graphs_;
    std::vector<std::unique_ptr<MapItem>> maps_;
    StatusWidget status_;
    ClockWidget clock_;
    std::vector<std::unique_ptr<LineWidget>> lines_;
    std::vector<std::unique_ptr<ArtWidget>> art_;
    ItemPictures pictures_;        // of the items of the page
    AlertStripWidget strip_;
    RecordSign recordSign_;
    std::string said_;  // see say()
    uint32_t saidMs_ = 0;
    int stripValue_ = -1;          // the value in it, as in display.json "values"; -1: none
    int stripSlot_ = -1;
    dash::ValueDisplay stripDisplay_;
    dash::ValueSmoother stripSmoother_;
    std::vector<CanvasWidget*> widgets_;  // everything on the page, in drawing order
    std::vector<Rect> occupied_;   // their places without the pixel shift, for the animal
    bool clockSeconds_ = false;
    bool clockHour12_ = false;
    uint16_t clockColor_ = 0xFFFF;
    dash::ShiftLight shiftLight_;
    std::vector<int> lampLights_;  // per light of the compositor: which shift light it is a part of
    int rpmSlot_ = -1;             // catalog slot of the RPM channel, -1: no shift lights
    dash::ColdEngine coldEngine_;
    int coldSlot_ = -1;            // of the temperature it looks at, -1: none, so it is never cold
    Source coldValue_;             // that temperature
    dash::ColdNow coldNow_;        // for the gauges, while it is cold
    dash::SignalWatch signals_;
    dash::AlertEvaluator alerts_;
    dash::PeakKeeper peaks_;
    dash::MotionPeaks motionPeaks_;  // of the G-meter, whatever page is up
    GraphMemories graphMemory_;
    uint32_t graphSource_ = 0;       // the profile that it is of
    int motionSlots_[dash::kMotionCount] = {-1, -1, -1};  // catalog slots of the G-forces
    dash::NeedleSweep sweep_;
    float sweepShare_ = 0;         // of this update
    uint8_t sweepPage_ = 0;
    dash::PageSwitcher switcher_;  // the pages that come by themselves
    std::vector<int> ruleSlots_;   // catalog slot of the value of each rule, -1: none
    std::vector<dash::ValueReading> ruleReadings_;
    uint32_t pageChoice_ = 0;      // Runtime::pageChoice that switcher_ knows
    uint8_t shownPage_ = 0;        // the page on the screen: the chosen one, or that of a rule
    bool demo_ = false;            // what the signals and the peaks saw is made up
    std::vector<Rect> changed_;    // by the background's animation
    int speedSlot_ = -1;           // catalog slots the animal reacts to, -1: none
    int moodRpmSlot_ = -1;
    uint32_t backgrounds_ = 0;     // app::requests.backgrounds when the page was built
    uint16_t statusText_ = 0xBDF7;
    size_t shiftIndex_ = 0;
    uint32_t lastShiftMs_ = 0;
};
