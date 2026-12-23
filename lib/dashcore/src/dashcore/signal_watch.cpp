#include "signal_watch.h"

#include <algorithm>

#include "ms_time.h"

namespace dash {

void SignalWatch::Signal::take(uint32_t atMs) {
    if (readings > 0) {
        if (atMs == lastMs) return;
        periodMs = smoothedPeriod(periodMs, std::min(msAge(atMs, lastMs), kMaxPeriodMs));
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

void SignalWatch::update(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs) {
    engine_.update(table, nowMs, staleAfterMs);
    const uint32_t blind = looked_ ? msAge(nowMs, lookedMs_) : 0;
    lookedMs_ = nowMs;
    looked_ = true;
    bool any = false, fresh = false;
    uint32_t newestMs = 0;
    for (size_t i = 0; i < signals_.size(); ++i) {
        const ValueReading r = table.read(i, nowMs, staleAfterMs);
        Signal& s = signals_[i];
        if (r.state == ValueState::Missing) {
            s = Signal{};
            continue;
        }
        s.take(r.atMs);
        if (r.state == ValueState::Stale && s.overdue(nowMs, staleAfterMs)) s.late = true;
        fresh = fresh || r.state == ValueState::Fresh;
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
    if (blind >= kBlindMs) {
        for (Signal& s : signals_) {
            if (s.readings > 0) s.excuse(blind, nowMs, staleAfterMs);
        }
    }
    all_.take(newestMs);
    if (!fresh && all_.overdue(nowMs, staleAfterMs)) all_.late = true;
}

bool SignalWatch::lost(int slot) const {
    if (slot < 0 || size_t(slot) >= signals_.size() || allLost()) return false;
    return signals_[size_t(slot)].late && engine_.state() != EngineState::Off;
}

}  // namespace dash
