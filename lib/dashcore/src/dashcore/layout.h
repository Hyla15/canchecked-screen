#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "channels.h"
#include "gauge.h"
#include "screen_config.h"
#include "value_catalog.h"
#include "value_table.h"
#include "viewport.h"

// Screen layouts. A layout only decides geometry: where each slot goes on a given screen.
// The shared widgets (src/display/widgets) draw the values, handle "--" for stale data
// and redraw only what changed, so a new layout is one source file in layouts/ that
// registers itself with DASH_REGISTER_LAYOUT.

namespace dash {

enum class WidgetKind : uint8_t {
    BigValue,  // the main number, optionally with a bar
    Value,     // a normal value with label and unit
};

struct LayoutSlotSpec {
    const char* name;
    WidgetKind kind;
    std::vector<Channel> preferred;  // automatic assignment takes the first one available
};

enum class SettingType : uint8_t { Bool, Int, Float };

struct SettingSpec {
    const char* key;
    const char* label;
    SettingType type;
    double defaultValue;
    double min;
    double max;
};

struct LayoutMeta {
    const char* id;           // stable, used in display.json
    const char* name;
    const char* description;
    bool supportsRound;
    bool supportsRect;
    uint16_t minWidth;
    uint16_t minHeight;
    std::vector<LayoutSlotSpec> slots;
    std::vector<SettingSpec> settings;
    int order;                // position in lists
};

struct LayoutPlacement {
    std::vector<Rect> slots;  // one per LayoutMeta::slots entry; empty = not shown
    Rect status;              // CAN status line; empty = none
};

class Layout {
public:
    virtual ~Layout() = default;
    virtual const LayoutMeta& meta() const = 0;

    // Places the slots on the screen. `used[i]` tells whether slot i has a value; layouts
    // give the space of unused slots to the others. All rects are even-aligned (AMOLED)
    // and stay inside the visible area with room for a 2-pixel shift (burn-in).
    virtual LayoutPlacement arrange(const Viewport& vp, const LayoutSettings& settings,
                                    const std::vector<bool>& used) const = 0;

    bool supports(const Viewport& vp) const;
    // A setting's value, clamped to its range; the default if not set.
    double setting(const LayoutSettings& settings, const char* key) const;
};

class LayoutRegistry {
public:
    static bool add(const Layout* layout);
    static const Layout* find(const std::string& id);
    static std::vector<const Layout*> all();  // by order, then id
    static std::vector<const Layout*> compatible(const Viewport& vp);
    // The layout `id` if it fits `vp`; otherwise (`fallback` true) the first that does, or
    // nullptr when none fits.
    static const Layout* forScreen(const std::string& id, const Viewport& vp, bool& fallback);
};

// Registers a layout class at start-up. dashcore is linked without an archive
// (library.json "libArchive": false), so the registration is never dropped by the linker.
#define DASH_REGISTER_LAYOUT(Type)                                                   \
    namespace {                                                                      \
    const Type kLayoutInstance_##Type;                                               \
    [[maybe_unused]] const bool kLayoutRegistered_##Type =                           \
        ::dash::LayoutRegistry::add(&kLayoutInstance_##Type);                        \
    }

// --- Assigning values to slots -------------------------------------------------------

struct AssignedValue {
    int slot = -1;         // value-table slot (index in the catalog); -1 = empty
    int screenValue = -1;  // index in ScreenConfig::values, for label/unit overrides
};

// Which value goes into each layout slot.
//  - Explicit (page.assign): the listed keys, in slot order.
//  - Automatic: first every slot gets its preferred channel if available, then the
//    remaining slots are filled with the remaining enabled values in list order.
// A disabled value is never shown; automatic mode also skips what the profile cannot decode.
std::vector<AssignedValue> assignValues(const LayoutMeta& meta, const PageConfig& page,
                                        const ScreenConfig& screen, const ValueCatalog& catalog);

// A page with a fixed layout as it is shown: the value of each slot and where the slots are
// (a slot without a value gives its room to the others).
struct PagePlan {
    std::vector<AssignedValue> assigned;  // one per LayoutMeta::slots entry
    LayoutPlacement placement;
};
PagePlan planPage(const Layout& layout, const PageConfig& page, const ScreenConfig& screen,
                  const ValueCatalog& catalog, const Viewport& vp);

// Values of a custom page, one per item; a status item, or a value that is disabled or that
// the profile does not know, gets slot -1.
std::vector<AssignedValue> assignCustom(const CustomLayout& layout, const ScreenConfig& screen,
                                        const ValueCatalog& catalog);

struct ValueDisplay {
    std::string label;
    std::string unit;
    uint8_t decimals = 0;
    std::string sample;  // widest text the widget must fit, e.g. "-188" or "88.8"
    GaugeScale scale;    // of its gauges
    Conversion shown;    // from the value's own unit to `unit`

    // A reading, and a number of display.json (the ends of a bar), as they show.
    ValueReading reading(ValueReading r) const {
        r.value = number(r.value);
        return r;
    }
    float number(float own) const { return float(shown.apply(own)); }
};

// Label, unit, decimals and gauge scale for an assigned value: catalog defaults with the
// screen config's overrides applied. The unit: the one chosen for this value, or for the whole
// dashboard. A text typed as its unit is only a text: nothing is converted then.
// `part`: the label and the scale that a gauge with more values gives it.
ValueDisplay displayFor(const AssignedValue& a, const ScreenConfig& screen,
                        const ValueCatalog& catalog, const GaugePart* part = nullptr);

// The value `key` as a page names it. No slot when the profile does not have it, or when it is off in
// the value list: its alerts are off then, so it must not show as if somebody watched over it.
AssignedValue namedValue(const std::string& key, const ScreenConfig& screen, const ValueCatalog& catalog);

// A reading as the screen writes it, in at most kMaxValueText characters: "--" when it is not
// fresh, and never "-0".
constexpr size_t kMaxValueText = 15;
std::string valueText(const ValueReading& reading, uint8_t decimals);

// How an alert is called in a log: "CLT > 105 °C", "Oil P: PULL OVER". `d`: the value it is of.
std::string alertName(const AlertRule& rule, const ValueDisplay& d);

// Where an alert of a value that is not on the page shows: a strip across the screen, over the
// lowest values and above the status line. On a round screen its ends are cut off.
Rect alertStripRect(const Viewport& vp);
// The sign that a log is recorded: below the status line, inside a ring of shift lights.
Rect recordSignRect(const Viewport& vp);

}  // namespace dash
