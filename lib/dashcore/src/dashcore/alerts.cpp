#include "alerts.h"

#include <cmath>

#include "ms_time.h"

namespace dash {

void AlertEvaluator::configure(const std::vector<ScreenValue>& values) {
    std::vector<std::vector<Rule>> next(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
        if (!values[i].enabled) continue;  // a value that is off never alerts
        for (size_t j = 0; j < values[i].alerts.size(); ++j) {
            Rule r{values[i].alerts[j]};
            // Same rule at the same place: keep its state, so a page switch or the pixel
            // shift does not restart an acknowledged flash.
            if (i < rules_.size() && j < rules_[i].size() && rules_[i][j].rule == r.rule) r = rules_[i][j];
            next[i].push_back(r);
        }
    }
    rules_ = std::move(next);
}

size_t AlertEvaluator::acknowledge() {
    size_t n = 0;
    for (auto& list : rules_) {
        for (Rule& r : list) {
            if (r.active && r.rule.style == AlertStyle::Flash && !r.acked) {
                r.acked = true;
                ++n;
            }
        }
    }
    return n;
}

void AlertEvaluator::update(size_t index, const ValueReading& reading, uint32_t nowMs) {
    if (index >= rules_.size()) return;
    const bool fresh = reading.state == ValueState::Fresh && std::isfinite(reading.value);
    for (Rule& r : rules_[index]) {
        bool now = false;
        if (fresh) {
            switch (r.rule.when) {
                case AlertWhen::Above: now = reading.value >= r.rule.limit; break;
                case AlertWhen::Below: now = reading.value <= r.rule.limit; break;
                case AlertWhen::Bit: {
                    const long long n = std::llround(reading.value);
                    now = n >= 0 && ((n >> r.rule.bit) & 1) != 0;
                    break;
                }
            }
        }
        if (now) {
            r.lastTrueMs = nowMs;
            r.everTrue = true;
        }
        // Missing data ends an alert at once: "--" in alarm colours would be misleading.
        r.active = fresh && r.everTrue && (now || !msElapsed(nowMs, r.lastTrueMs, kAlertHoldMs));
        if (!r.active) r.acked = false;  // the next time it is new again
    }
}

AlertState AlertEvaluator::state(size_t index) const {
    AlertState out;
    if (index >= rules_.size()) return out;
    for (const Rule& r : rules_[index]) {
        if (!r.active) continue;
        const AlertStyle style = r.acked ? AlertStyle::Background : r.rule.style;
        if (!out.active || uint8_t(style) >= uint8_t(out.style)) {
            out.active = true;
            out.style = style;
            out.color = r.rule.color;
            out.text = r.rule.text.empty() ? nullptr : r.rule.text.c_str();
        }
        out.acknowledged = out.acknowledged || r.acked;
    }
    if (out.active && out.text == nullptr) {  // the strongest rule has no text: any other's
        for (const Rule& r : rules_[index]) {
            if (r.active && !r.rule.text.empty()) {
                out.text = r.rule.text.c_str();
                break;
            }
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
