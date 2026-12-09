#include "alerts.h"

#include <cmath>

namespace dash {

void AlertEvaluator::configure(const std::vector<ScreenValue>& values) {
    rules_.assign(values.size(), {});
    for (size_t i = 0; i < values.size(); ++i) {
        if (!values[i].enabled) continue;  // a value that is off never alerts
        for (const AlertRule& r : values[i].alerts) rules_[i].push_back(Rule{r});
    }
}

void AlertEvaluator::update(size_t index, const ValueReading& reading, uint32_t nowMs) {
    if (index >= rules_.size()) return;
    const bool fresh = reading.state == ValueState::Fresh && std::isfinite(reading.value);
    for (Rule& r : rules_[index]) {
        const bool now = fresh && (r.rule.above ? reading.value >= r.rule.limit : reading.value <= r.rule.limit);
        if (now) {
            r.lastTrueMs = nowMs;
            r.everTrue = true;
        }
        // Missing data ends an alert at once: "--" in alarm colours would be misleading.
        r.active = fresh && r.everTrue && (now || nowMs - r.lastTrueMs < kAlertHoldMs);
    }
}

AlertState AlertEvaluator::state(size_t index) const {
    AlertState out;
    if (index >= rules_.size()) return out;
    for (const Rule& r : rules_[index]) {
        if (!r.active) continue;
        if (!out.active || uint8_t(r.rule.style) >= uint8_t(out.style)) {
            out.active = true;
            out.style = r.rule.style;
            out.color = r.rule.color;
        }
    }
    return out;
}

bool AlertEvaluator::flash(uint32_t& color) const {
    for (size_t i = 0; i < rules_.size(); ++i) {
        const AlertState s = state(i);
        if (s.active && s.style == AlertStyle::Flash) {
            color = s.color;
            return true;
        }
    }
    return false;
}

}  // namespace dash
