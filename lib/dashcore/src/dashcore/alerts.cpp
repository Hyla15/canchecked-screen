#include "alerts.h"

#include <cmath>

#include "ms_time.h"

namespace dash {
namespace {

bool usable(const ValueReading& r) { return r.state == ValueState::Fresh && std::isfinite(r.value); }

// Whether `value` is where a rule or condition wants it.
bool matches(AlertWhen when, float limit, uint8_t bit, float value) {
    switch (when) {
        case AlertWhen::Above: return value >= limit;
        case AlertWhen::Below: return value <= limit;
        case AlertWhen::Bit: {
            const long long n = std::llround(value);
            return n >= 0 && ((n >> bit) & 1) != 0;
        }
    }
    return false;
}

}  // namespace

void AlertEvaluator::configure(const std::vector<ScreenValue>& values, const ValueCatalog& catalog) {
    std::vector<Watched> next(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
        if (!values[i].enabled || values[i].alerts.empty()) continue;  // a value that is off never alerts
        next[i].slot = catalog.findKey(values[i].key);
        for (size_t j = 0; j < values[i].alerts.size(); ++j) {
            Rule r;
            r.rule = values[i].alerts[j];
            // Same rule at the same place: keep its state, so a page switch or the pixel
            // shift does not restart an acknowledged flash.
            if (i < values_.size() && j < values_[i].rules.size() && values_[i].rules[j].rule == r.rule) {
                r = values_[i].rules[j];
            }
            r.conditionSlot = r.rule.onlyIf.key.empty() ? -1 : catalog.findKey(r.rule.onlyIf.key);
            next[i].rules.push_back(r);
        }
    }
    values_ = std::move(next);
}

size_t AlertEvaluator::acknowledge() {
    size_t n = 0;
    for (Watched& w : values_) {
        for (Rule& r : w.rules) {
            if (r.active && r.rule.style == AlertStyle::Flash && !r.acked) {
                r.acked = true;
                ++n;
            }
        }
    }
    return n;
}

void AlertEvaluator::update(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs) {
    const auto read = [&](int slot) {
        return slot >= 0 ? table.read(size_t(slot), nowMs, staleAfterMs) : ValueReading{};
    };
    for (Watched& w : values_) {
        if (w.rules.empty()) continue;
        const ValueReading reading = read(w.slot);
        const bool fresh = usable(reading);
        for (Rule& r : w.rules) {
            bool now = fresh && matches(r.rule.when, r.rule.limit, r.rule.bit, reading.value);
            const AlertCondition& c = r.rule.onlyIf;
            if (now && !c.key.empty()) {
                const ValueReading other = read(r.conditionSlot);
                now = usable(other) && matches(c.when, c.limit, 0, other.value);
            }
            if (now && !r.isTrue) r.trueSinceMs = nowMs;
            r.isTrue = now;
            // Long enough; one that is on already does not have to wait again.
            const bool on = now && (r.active || msElapsed(nowMs, r.trueSinceMs, r.rule.forMs));
            if (on) r.lastTrueMs = nowMs;
            // Missing data ends an alert at once: "--" in alarm colours would be misleading.
            r.active = fresh && (on || (r.active && !msElapsed(nowMs, r.lastTrueMs, kAlertHoldMs)));
            if (!r.active) r.acked = false;  // the next time it is new again
        }
    }
}

AlertState AlertEvaluator::state(size_t index) const {
    AlertState out;
    if (index >= values_.size()) return out;
    for (const Rule& r : values_[index].rules) {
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
        for (const Rule& r : values_[index].rules) {
            if (r.active && !r.rule.text.empty()) {
                out.text = r.rule.text.c_str();
                break;
            }
        }
    }
    return out;
}

bool AlertEvaluator::flash(uint32_t& color) const {
    for (size_t i = 0; i < values_.size(); ++i) {
        const AlertState s = state(i);
        if (s.active && s.style == AlertStyle::Flash) {
            color = s.color;
            return true;
        }
    }
    return false;
}

}  // namespace dash
