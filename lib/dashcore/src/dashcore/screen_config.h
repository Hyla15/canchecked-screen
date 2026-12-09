#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "value_catalog.h"

// What the screen shows: /config/display.json (see docs/profile-schema.md).
// Independent of the ECU: values refer to logical channels where possible, so a profile
// switch keeps the screen setup.

namespace dash {

constexpr int kScreenSchema = 1;

// One value the user wants available on screen, with optional display overrides.
struct ScreenValue {
    std::string key;    // ValueSource key: "rpm", "768:RPM", "x419360254:Name"
    bool enabled = true;
    std::string label;  // empty: default label
    std::string unit;   // empty: default unit
    int8_t decimals = -1;  // -1: default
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

struct PageConfig {
    std::string layout = "big1small4";
    bool autoAssign = true;
    std::vector<std::string> assign;  // explicit: value key per layout slot ("" = empty)
    LayoutSettings settings;
};

struct ScreenConfig {
    std::vector<ScreenValue> values;
    std::vector<PageConfig> pages;
    uint8_t activePage = 0;
    bool pixelShift = true;  // move the picture a few pixels now and then (AMOLED burn-in)

    const PageConfig& page() const { return pages[activePage < pages.size() ? activePage : 0]; }
    PageConfig& page() { return pages[activePage < pages.size() ? activePage : 0]; }
    // Value sources that are not plain mapped channels and must be decoded as well.
    std::vector<ValueSource> sources() const;
};

// Defaults: every channel in order of importance, pages "big1small4" and "grid6".
ScreenConfig defaultScreenConfig();

bool parseScreenConfig(const char* json, size_t len, ScreenConfig& out,
                       std::vector<std::string>& warnings, std::string& err);
std::string serializeScreenConfig(const ScreenConfig& cfg);

}  // namespace dash
