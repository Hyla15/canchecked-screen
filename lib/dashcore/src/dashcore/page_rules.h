#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "value_table.h"

// Pages that come on the screen by themselves (display.json "pageRules", docs/profile-schema.md): while a
// value is above or below a limit, the page of that rule is shown, and after it the one that was
// chosen by hand. This only decides; who shows a page is LayoutEngine. The mock server has the same
// rules in tools/page_switcher.mjs: test/fixtures/page_rules.json ties them.

namespace dash {

struct GaugeScale;  // gauge.h

constexpr size_t kMaxPageRules = 8;
constexpr uint32_t kMaxPageRuleForMs = 60000;

struct PageRule {
    std::string key;     // the value it looks at
    bool below = false;  // at or under the limit, instead of at or above it
    float limit = 0;     // in the value's own unit
    uint32_t forMs = 0;  // only once it has been so for this long
    uint8_t page = 0;    // the page it shows, from 0

    bool sameWhen(const PageRule& o) const { return key == o.key && below == o.below && limit == o.limit && forMs == o.forMs; }
    bool operator==(const PageRule& o) const { return sameWhen(o) && page == o.page; }
    bool operator!=(const PageRule& o) const { return !(*this == o); }
};

// How far back over its limit a value has to go before the rule is over: a fortieth of the value's
// scale, and at most halfway from the limit to the end of it, or "above 5 km/h" would never be over.
float pageRuleMargin(const PageRule& rule, const GaugeScale& scale);

// Which rule has its page on the screen now. The first one in the list that applies counts.
//
// Someone who chooses a page wins: the rules that apply at that moment do nothing until they have
// been over. A page stays for kLeastOnPageMs before a rule changes it, also one that was chosen by
// hand. Without a value a rule does nothing, and that is not the same as being over.
class PageSwitcher {
public:
    static constexpr uint32_t kLeastOnPageMs = 3000;

    // `margins`: pageRuleMargin() of each rule. A rule that was there already goes on where it was, also
    // in another place in the list or with another page.
    void configure(const std::vector<PageRule>& rules, const std::vector<float>& margins, uint32_t nowMs);
    // Someone chose a page, also when that is the one on the screen.
    void chosen(uint32_t nowMs);
    // `readings`: the value of each rule. Returns the rule that has its page on the screen, or -1: the page
    // that was chosen by hand.
    int update(const std::vector<ValueReading>& readings, uint32_t nowMs);
    int showing() const { return showing_; }

private:
    struct State {
        PageRule rule;
        float margin = 0;
        bool over = false;     // the value is past the limit
        bool on = false;       // and has been for long enough
        bool blocked = false;  // someone chose another page: not before it has been over
        uint32_t sinceMs = 0;
    };
    void show(int rule, uint32_t nowMs);

    std::vector<State> rules_;
    int showing_ = -1;
    bool held_ = false;  // the page is on the screen for less than kLeastOnPageMs
    uint32_t shownMs_ = 0;
};

}  // namespace dash
