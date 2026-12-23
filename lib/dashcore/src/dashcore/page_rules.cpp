#include "page_rules.h"

#include <algorithm>
#include <cmath>

#include "gauge.h"
#include "ms_time.h"

namespace dash {

float pageRuleMargin(const PageRule& rule, const GaugeScale& scale) {
    const float room = rule.below ? scale.max - rule.limit : rule.limit - scale.min;
    return std::max(0.0f, std::min((scale.max - scale.min) / 40.0f, room / 2.0f));
}

void PageSwitcher::configure(const std::vector<PageRule>& rules, const std::vector<float>& margins, uint32_t nowMs) {
    std::vector<State> before;
    before.swap(rules_);
    std::vector<bool> taken(before.size(), false);
    int showing = -1;
    for (size_t i = 0; i < rules.size(); ++i) {
        State s;
        for (size_t k = 0; k < before.size(); ++k) {
            if (taken[k] || !before[k].rule.sameWhen(rules[i])) continue;
            taken[k] = true;
            s = before[k];
            if (int(k) == showing_) showing = int(i);
            break;
        }
        s.rule = rules[i];
        s.margin = i < margins.size() ? margins[i] : 0.0f;
        rules_.push_back(s);
    }
    if (showing_ >= 0 && showing < 0) show(-1, nowMs);
    showing_ = showing;
}

void PageSwitcher::chosen(uint32_t nowMs) {
    for (State& s : rules_) s.blocked = s.blocked || s.over;
    show(-1, nowMs);
}

void PageSwitcher::show(int rule, uint32_t nowMs) {
    showing_ = rule;
    held_ = true;
    shownMs_ = nowMs;
}

int PageSwitcher::update(const std::vector<ValueReading>& readings, uint32_t nowMs) {
    int want = -1;
    for (size_t i = 0; i < rules_.size(); ++i) {
        State& s = rules_[i];
        const bool known = i < readings.size() && readings[i].state == ValueState::Fresh && std::isfinite(readings[i].value);
        if (!known) {
            s.over = s.on = false;
            continue;
        }
        const float v = readings[i].value, room = s.over ? s.margin : 0.0f;
        const bool over = s.rule.below ? v <= s.rule.limit + room : v >= s.rule.limit - room;
        if (!over) {
            s.over = s.on = s.blocked = false;
            continue;
        }
        if (!s.over) s.sinceMs = nowMs;
        s.over = true;
        if (!s.on) s.on = msAge(nowMs, s.sinceMs) >= s.rule.forMs;
        if (want < 0 && s.on && !s.blocked) want = int(i);
    }
    if (held_ && msAge(nowMs, shownMs_) >= kLeastOnPageMs) held_ = false;
    if (want == showing_) return showing_;
    // Another rule for the page that is there already changes nothing on the screen.
    if (want >= 0 && showing_ >= 0 && rules_[size_t(want)].rule.page == rules_[size_t(showing_)].rule.page) {
        showing_ = want;
        return showing_;
    }
    if (!held_) show(want, nowMs);
    return showing_;
}

}  // namespace dash
