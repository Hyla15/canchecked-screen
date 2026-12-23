#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "background.h"
#include "boot_anim.h"
#include "cold_engine.h"
#include "custom_layout.h"
#include "gauge_look.h"
#include "gradient.h"
#include "log_plan.h"
#include "page_rules.h"
#include "shift_light.h"
#include "shown_unit.h"
#include "value_catalog.h"
#include "widget_style.h"

// What the screen shows: /config/display.json (see docs/profile-schema.md).
// Independent of the ECU: values refer to logical channels where possible, so a profile
// switch keeps the screen setup.

namespace dash {

constexpr int kScreenSchema = 1;

// How an alert shows, from mild to severe.
enum class AlertStyle : uint8_t {
    Number,      // the value's number in the alert colour
    Background,  // the value's background in the alert colour
    Screen,      // the whole screen background in the alert colour
    Flash,       // the whole screen background flashes in the alert colour
};

const char* alertStyleName(AlertStyle s);
bool alertStyleFromName(const char* name, AlertStyle& out);

enum class AlertWhen : uint8_t {
    Above,  // value >= limit
    Below,  // value <= limit
    Bit,    // bit `bit` of the value is 1 (bit masks such as EPS_Ev_Msk)
};

const char* alertWhenName(AlertWhen w);

// What an alert can ask of one other value, e.g. "only above 1500 rpm" (JSON "if").
struct AlertCondition {
    std::string key;  // ValueSource key; empty: no condition
    AlertWhen when = AlertWhen::Above;  // Above or Below
    float limit = 0.0f;

    bool operator==(const AlertCondition& o) const { return key == o.key && when == o.when && limit == o.limit; }
};

// One alert rule of a value.
struct AlertRule {
    AlertWhen when = AlertWhen::Above;
    float limit = 0.0f;  // Above and Below
    AlertStyle style = AlertStyle::Number;
    uint32_t color = 0xFF0000;  // 0xRRGGBB
    uint8_t bit = 0;            // Bit: 0..31
    std::string text;           // optional: shown instead of the label while active
    AlertCondition onlyIf;      // optional: only while this is true as well
    uint32_t forMs = 0;         // how long all of it must last first
    uint32_t keepMs = 0;        // how long it stays at least, also when the value is back
    uint32_t showMs = 0;        // how long it shows at most; 0: until it is over
    bool otherPages = true;     // shows while a page without this value is up too

    bool operator==(const AlertRule& o) const {
        return when == o.when && limit == o.limit && style == o.style && color == o.color &&
               bit == o.bit && text == o.text && onlyIf == o.onlyIf && forMs == o.forMs &&
               keepMs == o.keepMs && showMs == o.showMs && otherPages == o.otherPages;
    }
    bool operator!=(const AlertRule& o) const { return !(*this == o); }
};

constexpr size_t kMaxAlertsPerValue = 4;
constexpr size_t kMaxAlertText = 20;  // bytes (UTF-8)
constexpr uint32_t kMaxAlertForMs = 60000;
constexpr uint32_t kMaxAlertShowMs = 600000;  // also for keepMs

// What else a value shows: the highest or the lowest it has been (dash::PeakKeeper). A number has
// it behind its label, a gauge as a mark on its scale.
enum class PeakKind : uint8_t { None, Max, Min };
const char* peakName(PeakKind p);  // as in display.json, and on the screen: "max", "min"

// One value the user wants available on screen, with optional display overrides.
struct ScreenValue {
    std::string key;    // ValueSource key: "rpm", "768:RPM", "x419360254:Name"
    bool enabled = true;
    bool autoPlace = true;  // JSON "auto": also on the pages that choose their values themselves
    std::string label;  // empty: default label
    std::string unit;   // a text of the user's own, shown instead of the unit; empty: none
    ShownUnit showIn = ShownUnit::Own;  // Own: as the whole dashboard (ScreenConfig::units)
    int8_t decimals = -1;  // -1: default
    PeakKind peak = PeakKind::None;
    std::vector<AlertRule> alerts;
    // Scale of the value's gauges (JSON "gaugeMin", "gaugeMax"), in the channel's own unit;
    // unset: the default for the channel (dash::defaultGaugeScale), or its plausible range.
    bool hasGaugeMin = false;
    bool hasGaugeMax = false;
    float gaugeMin = 0.0f;
    float gaugeMax = 0.0f;
    ValueGradient gradient;  // a colour that goes along with it
};

// Layout settings: numbers by key (booleans as 0/1). Unknown keys are kept, so a setting
// of a newer firmware survives a round trip.
class LayoutSettings {
public:
    double get(const std::string& key, double fallback) const;
    bool has(const std::string& key) const;
    void set(const std::string& key, double value);
    const std::vector<std::pair<std::string, double>>& items() const { return items_; }

private:
    std::vector<std::pair<std::string, double>> items_;
};

// Assignment and settings of one layout on a page.
struct LayoutState {
    std::string layout;
    bool autoAssign = true;
    std::vector<std::string> assign;  // explicit: value key per layout slot ("" = empty)
    LayoutSettings settings;
    // How each layout slot draws its value (JSON "styles"), whatever value it gets. Shorter
    // than the slots: the rest are Number.
    std::vector<WidgetStyle> styles;
    // And where the label of a number goes (JSON "labelAligns"), the same way; the rest are Center.
    std::vector<LabelAlign> labelAligns;
};

// Screen colours as 0xRRGGBB (JSON "#RRGGBB"). The defaults are the phase-2 colours.
struct Theme {
    uint32_t background = 0x000000;
    uint32_t value = 0xFFFFFF;
    uint32_t label = 0x808080;
    uint32_t unit = 0xBDBDBD;
    uint32_t bar = 0x9C9C9C;
    uint32_t needle = 0xFF4A1C;  // gauge needles
};

// A page: the layout it shows now, and what it keeps of the others.
struct PageConfig : LayoutState {
    PageConfig() { layout = "big1small4"; }

    // Layouts this page used before, with their assignment and settings, so switching back
    // restores them (JSON "saved"). Never holds the current layout.
    std::vector<LayoutState> saved;
    // The page's own layout (layout "custom"). Kept while another layout is used, so
    // switching back brings it back.
    CustomLayout custom;
    // What is behind the values (JSON "background"): the theme colour, a colour, a picture or a
    // GIF, maybe with an animal.
    PageBackground background;
    // Colours and a default look of its own (JSON "theme", "gaugeLook"), of a page that was opened from someone
    // else's file; without them those of the screen (ScreenConfig::themeOf, lookOf).
    std::optional<Theme> theme;
    std::optional<GaugeLook> gaugeLook;

    bool isCustom() const { return layout == kCustomLayoutId; }
    WidgetStyle styleOf(size_t slot) const { return slot < styles.size() ? styles[slot] : WidgetStyle::Number; }
    LabelAlign labelAlignOf(size_t slot) const {
        return slot < labelAligns.size() ? labelAligns[slot] : LabelAlign::Center;
    }

    // Whether it shows an uploaded picture: as its background, or on a page of your own.
    bool usesFiles() const;

    // Makes `id` the page's layout. The current assignment, settings, styles and labels go to `saved`;
    // those saved earlier for `id` come back, otherwise it starts with automatic assignment.
    void switchLayout(const std::string& id);
};

// 0xRRGGBB to the panel's RGB565.
inline uint16_t toRgb565(uint32_t rgb) {
    return uint16_t(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

// And back, so that toRgb565() gives the same colour again.
inline uint32_t toRgb888(uint16_t c) {
    const uint32_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
    return (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
}

// A colour (RGB565) next to `c` that none of `used` (0xRRGGBB) has on the panel.
uint16_t unusedNear(uint16_t c, const std::vector<uint32_t>& used);

// Black or white: what can be read best on `rgb`.
uint32_t textColorOn(uint32_t rgb);
// Whether `rgb` can be told from `behind` at a glance.
bool standsOut(uint32_t rgb, uint32_t behind);
// `rgb`, or black or white where it would be lost.
uint32_t readableOn(uint32_t rgb, uint32_t behind);

// How often the values redraw, 0 (calm) .. 10 (as fast as the screen updates).
constexpr uint8_t kRefreshMax = 10;
constexpr uint8_t kRefreshDefault = 5;
// Redraw interval of a value at a refresh level, in ms. 0 = every frame. Between redraws
// the shown value is the average of the readings since the last one.
uint32_t refreshIntervalMs(uint8_t level);

constexpr size_t kMaxPages = 8;
constexpr size_t kMaxScreenValues = 256;  // in the list; four times what can be decoded at once

struct ScreenConfig {
    std::vector<ScreenValue> values;
    // The values that are A minus B (JSON "differences"). Their labels, units, alerts and so on are
    // in `values`, as those of any value; the key there is differenceKey(id).
    std::vector<Difference> differences;
    std::vector<PageConfig> pages;
    uint8_t activePage = 0;  // the one that was chosen; a rule can show another one for a while
    std::vector<PageRule> pageRules;  // the pages that come by themselves, at most kMaxPageRules
    bool pixelShift = true;  // move the picture a few pixels now and then (AMOLED burn-in)
    uint8_t refresh = kRefreshDefault;  // 0..kRefreshMax, see refreshIntervalMs()
    Theme theme;
    UnitChoice units;             // what temperatures, pressures and the speed are shown in
    ShiftLightConfig shiftLight;  // on every page, driven by the RPM channel
    ColdEngineConfig coldEngine;  // what they do while the engine is cold
    StartupConfig startup;        // the animation while the dashboard starts
    // The look of every gauge without one of its own (JSON "gaugeLook"): the gauges of the
    // fixed layouts and custom items without "look".
    GaugeLook gaugeLook;
    StillWhileDriving stillWhileDriving;  // animated backgrounds stand still while driving
    // An alarm when a signal that alerts look at is gone while the engine runs, or all of them
    // (dash::SignalWatch). On unless it was turned off, also in a file without it.
    bool signalLostAlert = true;
    LogConfig log;

    const PageConfig& page() const { return pages[activePage < pages.size() ? activePage : 0]; }
    PageConfig& page() { return pages[activePage < pages.size() ? activePage : 0]; }
    const Theme& themeOf(const PageConfig& p) const { return p.theme ? *p.theme : theme; }
    const GaugeLook& lookOf(const PageConfig& p) const { return p.gaugeLook ? *p.gaugeLook : gaugeLook; }
    // Value sources from the CAN bus that are not plain mapped channels and must be decoded as well: the
    // value list, the explicit assignments of every page, the values and maps of custom pages (not the
    // saved layouts), what alerts, the cold engine and the page rules look at, the A and B of the differences, and what is logged.
    std::vector<ValueSource> sources() const;
    // The maps that are collected (correction_map.h): those of every page, each once. Of two that measure the
    // same, the rules of the first count.
    std::vector<std::shared_ptr<const MapOptions>> maps() const;
    // Whether `o` needs the same values in the same places of the value table.
    bool sameSources(const ScreenConfig& o) const { return differences == o.differences && sources() == o.sources(); }
};

// Defaults: every channel in order of importance, pages "big1small4" and "grid6".
ScreenConfig defaultScreenConfig();

// The standard screen of safe mode: the pages and colours of defaultScreenConfig(), with the values
// of `yours`, their alerts and their units.
ScreenConfig safeScreenConfig(const ScreenConfig& yours);

// Accepts files of older firmware (fields added later are optional, so the schema stays 1
// and an older firmware after a rollback can still read what a newer one wrote).
bool parseScreenConfig(const char* json, size_t len, ScreenConfig& out,
                       std::vector<std::string>& warnings, std::string& err);
std::string serializeScreenConfig(const ScreenConfig& cfg);

// The settings to use, from what was found of display.json: whether there is one, and what is in it (nullptr: it could not
// be read). One that is there but cannot be used gives the standard screen with `unread`: the user's alerts are off then, which
// the screen has to say, and nothing may be written over the file but what the user saves.
struct FoundScreen {
    ScreenConfig config;
    bool unread = false;
};
FoundScreen screenFromFile(bool there, const std::string* text, std::vector<std::string>& warnings);

}  // namespace dash
