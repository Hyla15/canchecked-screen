#include "own_value_feed.h"

#include "ms_time.h"

namespace dash {

void OwnValueFeed::configure(const ValueCatalog& catalog) {
    for (size_t i = 0; i < kMotionCount; ++i) motion_[i] = catalog.find(ValueSource::ofMotion(Motion(i)));
    pairs_.clear();
    for (size_t slot = 0; slot < catalog.size(); ++slot) {
        const CatalogEntry& e = catalog[slot];
        if (e.source.kind != ValueSource::Kind::Difference) continue;
        // One that makes no sense (two kinds of values) has no number.
        pairs_.push_back(e.available ? Pair{slot, e.partA, e.partB} : Pair{slot, -1, -1});
    }
}

void OwnValueFeed::put(ValueTable& table, const MotionReading& motion) const {
    for (size_t i = 0; i < kMotionCount; ++i) {
        if (motion_[i] >= 0) table.set(size_t(motion_[i]), motion.g[i], motion.atMs);
    }
}

void OwnValueFeed::update(ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs) {
    if (pairs_.empty() || !msElapsed(nowMs, lastMs_, kIntervalMs)) return;
    lastMs_ = nowMs;
    const auto read = [&](int slot) {
        return slot >= 0 ? table.read(size_t(slot), nowMs, staleAfterMs) : ValueReading{};
    };
    for (const Pair& p : pairs_) {
        const ValueReading a = read(p.a), b = read(p.b);
        // Written again while nothing changed as well: it is as fresh as A and B are.
        if (a.state == ValueState::Fresh && b.state == ValueState::Fresh) table.set(p.slot, a.value - b.value, nowMs);
        else table.clear(p.slot);
    }
}

}  // namespace dash
