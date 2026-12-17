#include "peaks.h"

#include <cmath>
#include <utility>

#include "ms_time.h"

namespace dash {

void PeakKeeper::configure(const std::vector<ScreenValue>& values, const ValueCatalog& catalog, uint32_t source) {
    if (source != source_) values_.clear();
    source_ = source;
    rpmSlot_ = catalog.findChannel(Channel::Rpm);
    std::vector<Kept> next(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
        if (!values[i].enabled || values[i].peak == PeakKind::None) continue;
        next[i].key = values[i].key;
        next[i].kind = values[i].peak;
        for (const Kept& had : values_) {  // the list can have another order now
            if (had.key == next[i].key && had.kind == next[i].kind) next[i] = had;
        }
        next[i].slot = catalog.findKey(values[i].key);
    }
    values_ = std::move(next);
}

bool PeakKeeper::engineRuns(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs) {
    if (rpmSlot_ < 0) return true;
    const ValueReading rpm = table.read(size_t(rpmSlot_), nowMs, staleAfterMs);
    const bool turns = rpm.state == ValueState::Fresh && rpm.value >= kPeakRpm;
    if (turns && !turns_) turnsSinceMs_ = nowMs;
    turns_ = turns;
    settled_ = turns && (settled_ || msElapsed(nowMs, turnsSinceMs_, kPeakAfterMs));
    return settled_;
}

void PeakKeeper::update(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs) {
    const bool runs = engineRuns(table, nowMs, staleAfterMs);
    for (Kept& k : values_) {
        if (k.kind == PeakKind::None || k.slot < 0 || (k.kind == PeakKind::Min && !runs)) continue;
        const ValueReading r = table.read(size_t(k.slot), nowMs, staleAfterMs);
        if (r.state != ValueState::Fresh || !std::isfinite(r.value)) continue;
        if (k.known && (k.kind == PeakKind::Max ? r.value <= k.value : r.value >= k.value)) continue;
        k.known = true;
        k.value = r.value;
    }
}

ValueReading PeakKeeper::peak(size_t index) const {
    ValueReading out;
    if (index >= values_.size() || !values_[index].known) return out;
    out.state = ValueState::Fresh;
    out.value = values_[index].value;
    return out;
}

size_t PeakKeeper::clear() {
    size_t n = 0;
    for (Kept& k : values_) {
        if (k.known) ++n;
        k.known = false;
    }
    return n;
}

}  // namespace dash
