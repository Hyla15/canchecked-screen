#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "screen_config.h"
#include "value_catalog.h"
#include "value_table.h"

namespace dash {

// An alert stays on this long after what it is for has ended, so a value that hovers around
// the limit does not make the screen flicker.
constexpr uint32_t kAlertHoldMs = 1000;
// Whole-screen flash: this long on, then this long off.
constexpr uint32_t kFlashHalfPeriodMs = 400;

struct AlertState {
    bool active = false;
    AlertStyle style = AlertStyle::Number;
    uint32_t color = 0;          // 0xRRGGBB
    const char* text = nullptr;  // the rule's text, or nullptr; valid until configure()
    bool acknowledged = false;   // one of its flashes was acknowledged (shown as background)
};

// Checks the alert rules of the screen values (display.json "values[].alerts"). Values
// that are missing or stale never alert, and neither does a rule whose condition looks at
// such a value. When several rules of a value are active, the most severe style wins; with
// the same style, the last rule in the list.
class AlertEvaluator {
public:
    // Takes the rules; `catalog` says in which slot of the value table each value is. Rules
    // that did not change keep their state (hold time, acknowledged).
    void configure(const std::vector<ScreenValue>& values, const ValueCatalog& catalog);

    // Checks every rule against what is in the table now.
    void update(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs);
    // The alert of screen value `index`.
    AlertState state(size_t index) const;

    // The flash of the most important value (list order) with an active flash rule that
    // was not acknowledged.
    bool flash(uint32_t& color) const;

    // Stops the flashing of the alerts that are active now (knob click, web page). They
    // stay visible as a coloured background until they end; a new alert flashes again.
    // Returns the number of alerts acknowledged.
    size_t acknowledge();

private:
    struct Rule {
        AlertRule rule;
        int conditionSlot = -1;   // slot of rule.onlyIf.key, -1: not in the profile
        bool isTrue = false;      // at the last update, with its condition
        uint32_t trueSinceMs = 0;
        uint32_t lastTrueMs = 0;  // while active
        bool active = false;
        bool acked = false;
    };
    struct Watched {
        int slot = -1;  // of the value; -1: not in the profile
        std::vector<Rule> rules;
    };
    std::vector<Watched> values_;  // as display.json "values"
};

// True in the "on" half of the flash period.
inline bool flashOn(uint32_t nowMs) { return (nowMs / kFlashHalfPeriodMs) % 2 == 0; }

}  // namespace dash
