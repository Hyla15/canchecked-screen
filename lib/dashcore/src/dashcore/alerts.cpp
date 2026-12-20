#include "alerts.h"

#include <cmath>
#include <utility>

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

// Takes the whole screen.
bool coversScreen(AlertStyle s) { return s == AlertStyle::Screen || s == AlertStyle::Flash; }

}  // namespace

Behind coveredBy(uint32_t alert) {
    Behind out;
    out.color = alert;
    out.covered = true;
    return out;
}

ValueColors valueColors(const AlertState& a, uint32_t base, const Behind& behind, bool onFace) {
    ValueColors out;
    // The page's own colours stay as they were chosen; only a theme with both the same needs help.
    const bool keeps = onFace || (!behind.covered && base != behind.color);
    out.number = keeps ? base : readableOn(base, behind.color);
    if (behind.covered) out.alertBehind = behind.color;
    if (!a.active) return out;
    if (const uint32_t c = a[AlertStyle::Background]; c != kNoColor) {
        out.filled = true;
        out.fill = out.alertBehind = c;
        out.number = onFace ? base : readableOn(base, c);
    }
    if (const uint32_t c = a[AlertStyle::Number]; c != kNoColor) out.number = c;
    return out;
}

ValueColors stripColors(uint32_t alert, const Behind& behind) {
    ValueColors out;
    out.filled = true;
    out.fill = alert;
    out.number = textColorOn(alert);
    if (!standsOut(alert, behind.color)) std::swap(out.fill, out.number);
    return out;
}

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

void AlertEvaluator::setPage(const std::vector<size_t>& indexes) {
    for (Watched& w : values_) w.onPage = false;
    for (size_t i : indexes) {
        if (i < values_.size()) values_[i].onPage = true;
    }
}

size_t AlertEvaluator::acknowledge() {
    size_t n = 0;
    for (Watched& w : values_) {
        for (Rule& r : w.rules) {
            if (w.shows(r) && coversScreen(r.rule.style) && !r.acked) {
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
            if (on && !r.active) r.activeSinceMs = nowMs;
            const bool held = r.active && (!msElapsed(nowMs, r.lastTrueMs, kAlertHoldMs) ||
                                           !msElapsed(nowMs, r.activeSinceMs, r.rule.keepMs));
            // Missing data ends an alert at once: "--" in alarm colours would be misleading.
            r.active = fresh && (on || held);
            if (!r.active) r.acked = r.seen = r.timeUp = false;  // the next time it is new again
            // Its time starts when it can be seen: not on a page that does not show it.
            if (r.active && !r.seen && w.hasRoomFor(r)) {
                r.seen = true;
                r.seenSinceMs = nowMs;
            }
            if (r.seen && r.rule.showMs > 0 && msElapsed(nowMs, r.seenSinceMs, r.rule.showMs)) r.timeUp = true;
        }
    }
}

AlertState AlertEvaluator::state(size_t index) const {
    AlertState out;
    if (index >= values_.size()) return out;
    const Watched& w = values_[index];
    uint32_t ackedColor = kNoColor;
    for (const Rule& r : w.rules) {
        if (!w.shows(r)) continue;
        if (r.acked) {
            ackedColor = r.rule.color;
        } else {
            out.colors[size_t(r.rule.style)] = r.rule.color;
        }
        const AlertStyle style = r.acked ? AlertStyle::Background : r.rule.style;
        if (!out.active || uint8_t(style) >= uint8_t(out.style)) {
            out.active = true;
            out.style = style;
            out.color = r.rule.color;
            out.text = r.rule.text.empty() ? nullptr : r.rule.text.c_str();
            out.bit = r.rule.when == AlertWhen::Bit ? r.rule.bit : -1;
        }
        out.acknowledged = out.acknowledged || r.acked;
    }
    if (out[AlertStyle::Number] == kNoColor && out[AlertStyle::Background] == kNoColor) {
        out.colors[size_t(AlertStyle::Background)] = ackedColor;
    }
    if (out.active && out.text == nullptr) {  // the strongest rule has no text: any other's
        for (const Rule& r : w.rules) {
            if (w.shows(r) && !r.rule.text.empty()) {
                out.text = r.rule.text.c_str();
                break;
            }
        }
    }
    return out;
}

bool AlertEvaluator::firstWith(AlertStyle style, uint32_t& color) const {
    for (size_t i = 0; i < values_.size(); ++i) {
        const uint32_t c = state(i)[style];
        if (c != kNoColor) {
            color = c;
            return true;
        }
    }
    return false;
}

int AlertEvaluator::offPage() const {
    int found = -1;
    AlertStyle strongest = AlertStyle::Number;
    for (size_t i = 0; i < values_.size(); ++i) {
        if (values_[i].onPage) continue;
        const AlertState s = state(i);
        if (!s.active || (found >= 0 && uint8_t(s.style) <= uint8_t(strongest))) continue;
        found = int(i);
        strongest = s.style;
    }
    return found;
}

}  // namespace dash
