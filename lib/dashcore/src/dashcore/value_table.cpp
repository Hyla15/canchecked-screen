#include "value_table.h"

#include <algorithm>
#include <cstring>

#include "ms_time.h"

namespace dash {
namespace {

inline uint32_t floatToBits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    return u;
}

inline float bitsToFloat(uint32_t u) {
    float f;
    std::memcpy(&f, &u, sizeof f);
    return f;
}

// One write under the slot's sequence lock: odd while `write` runs, so readers retry.
template <class Write>
void lockedWrite(std::atomic<uint32_t>& seqLock, Write write) {
    const uint32_t seq = seqLock.load(std::memory_order_relaxed);
    seqLock.store(seq + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    write();
    seqLock.store(seq + 2, std::memory_order_release);
}

}  // namespace

uint32_t smoothedPeriod(uint32_t period, uint32_t gap) {
    if (period == 0) return gap;
    return gap < period ? (period + gap) / 2 : period + (gap - period) / 8;
}

ValueTable::ValueTable(size_t capacity) : capacity_(capacity), slots_(new Slot[capacity]) {}

void ValueTable::set(size_t slot, float value, uint32_t nowMs) {
    if (slot >= capacity_) return;
    Slot& s = slots_[slot];
    uint32_t period = 0;
    if (s.valid.load(std::memory_order_relaxed)) {
        const uint32_t gap = msAge(nowMs, s.timestampMs.load(std::memory_order_relaxed));
        period = smoothedPeriod(s.periodMs.load(std::memory_order_relaxed), std::min(gap, kMaxStaleAfterMs));
    }
    lockedWrite(s.seq, [&] {
        s.valueBits.store(floatToBits(value), std::memory_order_relaxed);
        s.timestampMs.store(nowMs, std::memory_order_relaxed);
        s.periodMs.store(period, std::memory_order_relaxed);
        s.valid.store(true, std::memory_order_relaxed);
    });
}

void ValueTable::clear(size_t slot) {
    if (slot >= capacity_) return;
    Slot& s = slots_[slot];
    lockedWrite(s.seq, [&] { s.valid.store(false, std::memory_order_relaxed); });
}

void ValueTable::clearAll() {
    for (size_t i = 0; i < capacity_; ++i) clear(i);
}

void ValueTable::forgetOld(uint32_t nowMs) {
    for (size_t i = 0; i < capacity_; ++i) {
        const Slot& s = slots_[i];
        if (s.valid.load(std::memory_order_relaxed) && msElapsed(nowMs, s.timestampMs.load(std::memory_order_relaxed), kForgetAfterMs)) clear(i);
    }
}

ValueReading ValueTable::read(size_t slot, uint32_t nowMs, uint32_t staleAfterMs) const {
    ValueReading r;
    if (slot >= capacity_) return r;
    const Slot& s = slots_[slot];

    uint32_t bits = 0, ts = 0, period = 0;
    bool valid = false;
    for (;;) {
        const uint32_t before = s.seq.load(std::memory_order_acquire);
        if (before & 1u) continue;  // write in progress
        bits = s.valueBits.load(std::memory_order_relaxed);
        ts = s.timestampMs.load(std::memory_order_relaxed);
        period = s.periodMs.load(std::memory_order_relaxed);
        valid = s.valid.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (s.seq.load(std::memory_order_relaxed) == before) break;
    }

    if (!valid) return r;
    r.value = bitsToFloat(bits);
    r.atMs = ts;
    r.periodMs = period;
    // A reader takes `nowMs` once and may read a value the writer stored after that moment:
    // the timestamp is then a little ahead of `nowMs`. That value is brand new (ms_time.h).
    r.ageMs = msAge(nowMs, ts);
    const uint32_t limit = std::max(staleAfterMs, std::min(period * 7 / 2, kMaxStaleAfterMs));
    r.state = (r.ageMs > limit) ? ValueState::Stale : ValueState::Fresh;
    return r;
}

}  // namespace dash
