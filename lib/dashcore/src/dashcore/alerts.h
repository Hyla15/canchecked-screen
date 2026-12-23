#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "screen_config.h"
#include "signal_watch.h"
#include "value_catalog.h"
#include "value_table.h"

namespace dash {

// An alert stays on this long after what it is for has ended, so a value that hovers around
// the limit does not make the screen flicker.
constexpr uint32_t kAlertHoldMs = 1000;
// Whole-screen flash: this long on, then this long off.
constexpr uint32_t kFlashHalfPeriodMs = 400;
// The alarm that a signal is gone shows this long at most when the engine may have been switched
// off: with the ignition off the RPM is gone as well, and the dashboard can still have power.
constexpr uint32_t kSignalLostShowMs = 30000;
// The colour of the alarm that nothing comes in any more.
constexpr uint32_t kNoDataColor = 0xFF0000;

// The alerts of one value that show now. They work together: one can colour the number while
// another lets the screen flash.
struct AlertState {
    AlertState() { colors.fill(kNoColor); }

    bool active = false;
    // What each style colours (0xRRGGBB), by AlertStyle; kNoColor: no alert does.
    std::array<uint32_t, size_t(AlertStyle::Flash) + 1> colors;
    uint32_t operator[](AlertStyle s) const { return colors[size_t(s)]; }
    // The most severe one, for where there is room for one colour (the strip).
    AlertStyle style = AlertStyle::Number;
    uint32_t color = 0;
    const char* text = nullptr;  // its text, or that of another one; nullptr: none. Valid until configure()
    int bit = -1;                // of a bit mask, whose number says nothing; -1: not about a bit
    bool signalLost = false;     // `text` says which signal is gone: there is no number to show
    bool acknowledged = false;   // one was taken off the whole screen (shown as background)
};

// What lies behind the values now.
struct Behind {
    uint32_t color = 0;     // 0xRRGGBB; of a picture: on average
    bool covered = false;   // an alert's colour over the whole screen instead of the page's background
};

// The colours of a value (0xRRGGBB).
struct ValueColors {
    uint32_t number = 0;
    bool filled = false;  // a block of the colour `fill` behind it; false: what is there shows
    uint32_t fill = 0;
    uint32_t alertBehind = kNoColor;  // an alert's colour behind the label and the unit as well
};

// The alert colour `alert` over the whole screen.
Behind coveredBy(uint32_t alert);

// The colours of a value with the alerts `a` (or none), whose number is `base` otherwise. Each
// alert colours one thing: the number, its background or the screen, so a number without an alert
// of its own keeps its colour while the screen flashes, also between the flashes. An alert's
// colour is taken as it was chosen, whatever is behind it. Only a text that is not in an alert's
// colour itself turns black or white where such a colour would hide it.
// `onFace`: the number lies on the face of a dial, and not on what is behind the value.
ValueColors valueColors(const AlertState& a, uint32_t base, const Behind& behind, bool onFace = false);

// The strip for a value that is not on the page: its fill, and the text in it (`number`). The
// two change places where the strip would not be seen (a black one on a black page).
ValueColors stripColors(uint32_t alert, const Behind& behind);

// Checks the alert rules of the screen values (display.json "values[].alerts"). A rule says
// nothing about a value that is missing or stale, nor does one whose condition looks at such a
// value. Active rules of a value with different styles show together; of those with the same
// style, the last rule in the list.
//
// That would leave a driver without the alert when its signal is gone. So each value with rules has
// one more for every signal that they look at (its own, those of their conditions; of a difference
// both its values, and none for a G-force, which is no signal): on while a
// SignalWatch says that it is lost, in the style and colour of the most severe rule that needs it,
// on every page. And when nothing comes in any more there is one alarm for all of it (noData()),
// also without any rules.
//
// A rule can be on without showing: when its time is over ("showMs"), or when it is only for
// the pages with its value ("otherPages") and another one is up. Everything below is about what
// shows.
class AlertEvaluator {
public:
    // Takes the rules; `catalog` says in which slot of the value table each value is. Rules
    // that did not change keep their state (hold time, acknowledged).
    void configure(const std::vector<ScreenValue>& values, const ValueCatalog& catalog);
    // Which values the page that is up has, after configure() (without it: none).
    void setPage(const std::vector<size_t>& indexes);

    // Checks every rule against what is in the table now. `watch`: which signals are gone, brought
    // up to date with the same table; nullptr: there is no alarm for that.
    void update(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs, const SignalWatch* watch = nullptr);
    // The alerts that came on at the last update, on whatever page.
    struct Began {
        int index = -1;                   // of the screen value; -1: nothing comes in any more
        const AlertRule* rule = nullptr;  // until configure()
        bool signalLost = false;          // rule->text says which one
    };
    const std::vector<Began>& began() const { return began_; }
    // The alerts of screen value `index`.
    AlertState state(size_t index) const;

    // The colour over the whole screen of the most important value (list order) that has it: one
    // that flashes, and one that stays (AlertStyle::Screen). Not when it was acknowledged.
    bool flash(uint32_t& color) const { return firstWith(AlertStyle::Flash, color); }
    bool wholeScreen(uint32_t& color) const { return firstWith(AlertStyle::Screen, color); }

    // The value whose alert needs a place of its own, as the page does not have it: the most
    // severe style first, then the order of the list. -1: none.
    int offPage() const;
    // The alarm that nothing comes in shows: before any of those, on every page.
    bool noData() const { return noData_.active && !noData_.timeUp; }

    // Whether any alert shows, on this page or in the strip.
    bool any() const;

    // Takes the alerts that are active now off the whole screen (knob click, web page): no more
    // flashing. They stay visible as a coloured background until they end, unless another alert
    // colours that value already; a new alert flashes again. Returns the number of alerts
    // acknowledged.
    size_t acknowledge();

private:
    struct Rule {
        AlertRule rule;
        int conditionSlot = -1;   // slot of rule.onlyIf.key, -1: not in the profile
        int lostSlot = -1;        // not a rule of display.json: on while this slot's signal is lost
        bool isTrue = false;      // at the last update, with its condition
        uint32_t trueSinceMs = 0;
        uint32_t lastTrueMs = 0;  // while active
        bool active = false;
        uint32_t activeSinceMs = 0;
        bool acked = false;
        bool seen = false;        // it has shown since it became active, from seenSinceMs on
        uint32_t seenSinceMs = 0;
        bool timeUp = false;      // it has shown long enough (rule.showMs)
    };
    struct Watched {
        int slot = -1;  // of the value; -1: not in the profile
        bool onPage = false;
        std::vector<Rule> rules;

        bool hasRoomFor(const Rule& r) const { return onPage || r.rule.otherPages; }
        bool shows(const Rule& r) const { return r.active && !r.timeUp && hasRoomFor(r); }
    };
    bool firstWith(AlertStyle style, uint32_t& color) const;
    static void addLostRules(Watched& w, const std::vector<ScreenValue>& values, const ValueCatalog& catalog);
    static void advance(Rule& r, bool now, bool mayHold, bool hasRoom, uint32_t showMs, uint32_t nowMs);
    static void advanceLost(Rule& r, bool now, const SignalWatch* watch, uint32_t nowMs);

    std::vector<Watched> values_;  // as display.json "values"
    Rule noData_;
    std::vector<Began> began_;
};

// True in the "on" half of the flash period.
inline bool flashOn(uint32_t nowMs) { return (nowMs / kFlashHalfPeriodMs) % 2 == 0; }

}  // namespace dash
