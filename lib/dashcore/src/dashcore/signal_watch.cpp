#include "signal_watch.h"

#include <algorithm>

#include "ms_time.h"

namespace dash {

void SignalWatch::Signal::take(uint32_t atMs, uint32_t mostMs) {
    if (readings > 0) {
        if (atMs == lastMs) return;
        // Without the time that does not count. What is left can be any part of its period, so that does not make it shorter.
        const uint32_t age = msAge(atMs, lastMs), counts = age - std::min(age, excusedMs);
        if (excusedMs == 0 || counts > periodMs) periodMs = smoothedPeriod(periodMs, std::min(counts, mostMs));
    }
    lastMs = atMs;
    excusedMs = 0;
    late = false;
    if (readings < kKnownAfter) ++readings;
}

bool SignalWatch::Signal::overdue(uint32_t nowMs, uint32_t staleAfterMs) const {
    return readings >= kKnownAfter && periodMs < kMaxPeriodMs &&
           msAge(nowMs, lastMs) - excusedMs > std::max(staleAfterMs, periodMs * 7 / 2);
}

void SignalWatch::Signal::excuse(uint32_t gapMs, uint32_t nowMs, uint32_t staleAfterMs) {
    const uint32_t age = msAge(nowMs, lastMs);
    excusedMs = gapMs < age - excusedMs ? excusedMs + gapMs : age;
    late = late && overdue(nowMs, staleAfterMs);  // one that was gone before that stays gone
}

uint32_t SignalWatch::Signal::gapBefore(uint32_t atMs) const {
    if (readings < kKnownAfter || atMs == lastMs) return 0;
    const uint32_t gap = msAge(atMs, lastMs);
    return gap > periodMs * 7 / 2 ? gap : 0;
}

void SignalWatch::configure(size_t slots, int rpmSlot, uint32_t source) {
    if (source != source_ || slots != signals_.size()) {
        signals_.resize(slots);
        reset();
    }
    source_ = source;
    engine_.configure(rpmSlot);
}

void SignalWatch::reset() {
    std::fill(signals_.begin(), signals_.end(), Signal{});
    all_ = Signal{};
    engine_.reset();
    looked_ = false;
}

void SignalWatch::update(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs, Excuse excused) {
    engine_.update(table, nowMs, staleAfterMs);
    const uint32_t blind = looked_ ? msAge(nowMs, lookedMs_) : 0;
    lookedMs_ = nowMs;
    looked_ = true;
    bool any = false, turnToCome = false;  // turnToCome: one that is not old yet, and need not have come again
    uint32_t newestMs = 0;
    for (size_t i = 0; i < signals_.size(); ++i) {
        const ValueReading r = table.read(i, nowMs, staleAfterMs);
        Signal& s = signals_[i];
        s.seen = r.state;
        s.seenMs = r.atMs;
        if (r.state == ValueState::Missing) {
            s = Signal{};
            continue;
        }
        if (!any || msAge(nowMs, r.atMs) < msAge(nowMs, newestMs)) newestMs = r.atMs;
        any = true;
    }
    if (!any) {
        all_ = Signal{};
        return;
    }
    if (const uint32_t gap = all_.gapBefore(newestMs); gap > 0) {
        for (Signal& s : signals_) {
            if (s.readings > 0 && msAge(newestMs, s.lastMs) >= gap) s.excuse(gap, nowMs, staleAfterMs);
        }
    }
    for (Signal& s : signals_) {
        if (s.seen == ValueState::Missing) continue;
        s.take(s.seenMs);
        turnToCome = turnToCome || (s.seen == ValueState::Fresh && !s.missedTurn(nowMs));
    }
    if (blind >= kBlindMs || excused != Excuse::None) {
        const uint32_t gap = blind >= kBlindMs || excused == Excuse::All ? blind : blind * 3 / 4;
        for (Signal& s : signals_) {
            if (s.readings > 0) s.excuse(gap, nowMs, staleAfterMs);
        }
    }
    // A silence is not the usual time between two messages: the next one, right after a single message, has to be seen as one too.
    all_.take(newestMs, all_.readings < kKnownAfter ? kMaxPeriodMs : std::max(kSilentMs, all_.periodMs * 7 / 2));
    if (excused == Excuse::All) {
        // A silence begins when the trouble is over, also one that was there before it.
        all_.excusedMs = msAge(nowMs, all_.lastMs);
        all_.late = false;
        return;
    }
    const bool silent = all_.overdue(nowMs, staleAfterMs);
    if (silent && !turnToCome) all_.late = true;
    if (all_.late || (!silent && all_.readings >= kKnownAfter && msAge(nowMs, newestMs) > std::max(kSilentMs, all_.periodMs * 7 / 2))) return;
    for (size_t i = 0; i < signals_.size(); ++i) {
        Signal& s = signals_[i];
        if (!s.late && s.readings > 0 && s.overdue(nowMs, staleAfterMs) && table.read(i, nowMs, staleAfterMs).state == ValueState::Stale) s.late = true;
    }
}

bool SignalWatch::lost(int slot) const {
    if (slot < 0 || size_t(slot) >= signals_.size() || allLost()) return false;
    return signals_[size_t(slot)].late && engine_.state() != EngineState::Off;
}

}  // namespace dash
