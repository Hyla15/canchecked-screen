#include "alerts.h"

#include <algorithm>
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
        for (const AlertRule& rule : values[i].alerts) {
            Rule r;
            r.rule = rule;
            r.conditionSlot = rule.onlyIf.key.empty() ? -1 : catalog.findKey(rule.onlyIf.key);
            next[i].rules.push_back(r);
        }
        addLostRules(next[i], values, catalog);
        // Same rule at the same place: keep its state, so a page switch or the pixel
        // shift does not restart an acknowledged flash.
        for (size_t j = 0; i < values_.size() && j < next[i].rules.size() && j < values_[i].rules.size(); ++j) {
            const Rule& had = values_[i].rules[j];
            Rule& r = next[i].rules[j];
            if (had.rule != r.rule || had.lostSlot != r.lostSlot) continue;
            const int conditionSlot = r.conditionSlot;
            r = had;
            r.conditionSlot = conditionSlot;
        }
    }
    values_ = std::move(next);
    began_.clear();
}

// A rule for each signal that the rules of `w` need: the value's own, and those of their conditions.
void AlertEvaluator::addLostRules(Watched& w, const std::vector<ScreenValue>& values, const ValueCatalog& catalog) {
    const size_t own = w.rules.size();
    const auto needSignal = [&](int slot, const AlertRule& by) {
        if (slot < 0) return;
        Rule* r = nullptr;
        for (size_t j = own; j < w.rules.size(); ++j) {
            if (w.rules[j].lostSlot == slot) r = &w.rules[j];
        }
        if (r == nullptr) {
            w.rules.emplace_back();
            r = &w.rules.back();
            r->lostSlot = slot;
            std::string name = catalog[size_t(slot)].label;
            for (const ScreenValue& v : values) {
                if (!v.label.empty() && catalog.findKey(v.key) == slot) name = v.label;
            }
            r->rule.text = name + " signal lost";
        } else if (uint8_t(by.style) < uint8_t(r->rule.style)) {
            return;  // of two as severe, the last one in the list
        }
        r->rule.style = by.style;
        r->rule.color = by.color;
    };
    const auto need = [&](int slot, const AlertRule& by) {
        if (slot < 0) return;
        const CatalogEntry& e = catalog[size_t(slot)];
        if (e.source.fromCan()) return needSignal(slot, by);
        if (e.source.kind != ValueSource::Kind::Difference || !e.available) return;
        needSignal(e.partB, by);
        needSignal(e.partA, by);
    };
    // Its own signal last: of two as severe, that is the text that shows.
    for (const bool ofItself : {false, true}) {
        for (size_t j = 0; j < own; ++j) {
            const AlertRule by = w.rules[j].rule;  // a copy: the list grows
            need(ofItself ? w.slot : w.rules[j].conditionSlot, by);
        }
    }
}

void AlertEvaluator::setPage(const std::vector<size_t>& indexes) {
    for (Watched& w : values_) w.onPage = false;
    for (size_t i : indexes) {
        if (i < values_.size()) values_[i].onPage = true;
    }
}

size_t AlertEvaluator::acknowledge() {
    size_t n = 0;
    if (noData() && !noData_.acked) {
        noData_.acked = true;
        ++n;
    }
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

// Brings a rule up to date: `now` it is true. `mayHold`: it can stay on for a moment after that;
// `hasRoom`: the page that is up shows it; `showMs`: how long it shows at most (0: until it is over).
void AlertEvaluator::advance(Rule& r, bool now, bool mayHold, bool hasRoom, uint32_t showMs, uint32_t nowMs) {
    if (now && !r.isTrue) r.trueSinceMs = nowMs;
    r.isTrue = now;
    // Long enough; one that is on already does not have to wait again.
    const bool on = now && (r.active || msElapsed(nowMs, r.trueSinceMs, r.rule.forMs));
    if (on) r.lastTrueMs = nowMs;
    if (on && !r.active) r.activeSinceMs = nowMs;
    const bool held = mayHold && r.active && (!msElapsed(nowMs, r.lastTrueMs, kAlertHoldMs) ||
                                              !msElapsed(nowMs, r.activeSinceMs, r.rule.keepMs));
    r.active = on || held;
    if (!r.active) r.acked = r.seen = r.timeUp = false;  // the next time it is new again
    // Its time starts when it can be seen: not on a page that does not show it.
    if (r.active && !r.seen && hasRoom) {
        r.seen = true;
        r.seenSinceMs = nowMs;
    }
    if (r.seen && showMs > 0 && msElapsed(nowMs, r.seenSinceMs, showMs)) r.timeUp = true;
}

// A rule for a signal that is gone. Its time is only limited while it is not sure that the engine
// runs, and starts to count when it came on: also when that was before it became unsure.
void AlertEvaluator::advanceLost(Rule& r, bool now, const SignalWatch* watch, uint32_t nowMs) {
    const bool sure = watch != nullptr && watch->engineSure();
    r.timeUp = r.timeUp && !sure;
    advance(r, now, /*mayHold=*/true, /*hasRoom=*/true, sure ? 0 : kSignalLostShowMs, nowMs);
}

void AlertEvaluator::update(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs, const SignalWatch* watch) {
    const auto read = [&](int slot) {
        return slot >= 0 ? table.read(size_t(slot), nowMs, staleAfterMs) : ValueReading{};
    };
    began_.clear();
    const auto noteStart = [&](const Rule& r, bool was, int index) {
        if (r.active && !was) began_.push_back(Began{index, &r.rule, r.lostSlot >= 0});
    };
    for (Watched& w : values_) {
        const int index = int(&w - values_.data());
        if (w.rules.empty()) continue;
        const ValueReading reading = read(w.slot);
        const bool fresh = usable(reading);
        for (Rule& r : w.rules) {
            const bool was = r.active;
            if (r.lostSlot >= 0) {
                advanceLost(r, watch != nullptr && watch->lost(r.lostSlot), watch, nowMs);
                noteStart(r, was, index);
                continue;
            }
            bool now = fresh && matches(r.rule.when, r.rule.limit, r.rule.bit, reading.value);
            const AlertCondition& c = r.rule.onlyIf;
            if (now && !c.key.empty()) {
                const ValueReading other = read(r.conditionSlot);
                now = usable(other) && matches(c.when, c.limit, 0, other.value);
            }
            // Missing data ends an alert at once: "--" does not say that the limit is still passed.
            // That it is gone is an alarm of its own (lostSlot).
            advance(r, now, /*mayHold=*/fresh, w.hasRoomFor(r), r.rule.showMs, nowMs);
            noteStart(r, was, index);
        }
    }
    const bool was = noData_.active;
    advanceLost(noData_, watch != nullptr && watch->allLost(), watch, nowMs);
    noteStart(noData_, was, -1);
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
            out.signalLost = r.lostSlot >= 0;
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
    if (style == AlertStyle::Flash && noData() && !noData_.acked) {
        color = kNoDataColor;
        return true;
    }
    for (size_t i = 0; i < values_.size(); ++i) {
        const uint32_t c = state(i)[style];
        if (c != kNoColor) {
            color = c;
            return true;
        }
    }
    return false;
}

bool AlertEvaluator::any() const {
    return noData() || std::any_of(values_.begin(), values_.end(), [](const Watched& w) {
        return std::any_of(w.rules.begin(), w.rules.end(), [&](const Rule& r) { return w.shows(r); });
    });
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
