#include "frame_stats.h"

#include <algorithm>
#include <cstring>

#include "ms_time.h"

namespace dash {
namespace {

size_t roundUpPow2(size_t n) {
    size_t p = 1;
    while (p < n) p <<= 1;
    return p;
}

inline uint32_t keyOf(uint32_t id, bool extended) {
    return (id & 0x1FFFFFFFu) | (extended ? 0x80000000u : 0u);
}

inline bool lessThan(const FrameStatsEntry& a, const FrameStatsEntry& b) {
    return keyOf(a.id, a.extended) < keyOf(b.id, b.extended);
}

}  // namespace

FrameStats::FrameStats(size_t capacity, uint32_t windowMs)
    : capacity_(roundUpPow2(capacity < 2 ? 2 : capacity)),
      mask_(capacity_ - 1),
      slots_(new Slot[capacity_]),
      windowMs_(windowMs ? windowMs : 1000) {}

FrameStats::Slot* FrameStats::find(uint32_t id, bool extended, bool insert) {
    const uint32_t key = keyOf(id, extended);
    size_t i = (key * 2654435761u) & mask_;
    for (size_t probe = 0; probe < capacity_; ++probe, i = (i + 1) & mask_) {
        Slot& s = slots_[i];
        if (!s.used) {
            if (!insert || used_ >= most()) return nullptr;
            s.used = true;
            s.entry = FrameStatsEntry{};
            s.entry.id = id;
            s.entry.extended = extended;
            s.windowCount = 0;
            ++used_;
            return &s;
        }
        if (keyOf(s.entry.id, s.entry.extended) == key) return &s;
    }
    return nullptr;
}

void FrameStats::record(const CanFrame& f) {
    Slot* s = find(f.id, f.extended, true);
    if (s == nullptr) {
        ++untracked_;
        return;
    }
    FrameStatsEntry& e = s->entry;
    e.dlc = f.dlc > 8 ? 8 : f.dlc;
    std::memcpy(e.data, f.data, sizeof e.data);
    e.lastMs = f.timestampMs;
    ++e.total;
    ++s->windowCount;
}

void FrameStats::tick(uint32_t nowMs) {
    if (!windowStarted_) {
        windowStartMs_ = nowMs;
        windowStarted_ = true;
        return;
    }
    const uint32_t elapsed = msAge(nowMs, windowStartMs_);
    if (elapsed < windowMs_) return;
    for (size_t i = 0; i < capacity_; ++i) {
        Slot& s = slots_[i];
        if (!s.used) continue;
        s.entry.rateHz = float(s.windowCount) * 1000.0f / float(elapsed);
        s.windowCount = 0;
    }
    windowStartMs_ = nowMs;
}

void FrameStats::reset() {
    for (size_t i = 0; i < capacity_; ++i) slots_[i] = Slot{};
    used_ = 0;
    untracked_ = 0;
    windowStarted_ = false;
}

size_t FrameStats::snapshot(FrameStatsEntry* out, size_t max) const {
    if (out == nullptr || max == 0) return 0;
    size_t n = 0;
    for (size_t i = 0; i < capacity_; ++i) {
        if (!slots_[i].used) continue;
        const FrameStatsEntry& e = slots_[i].entry;
        // Bounded insertion sort: keeps the `max` lowest IDs. The table is small.
        size_t j;
        if (n < max) {
            j = n++;
        } else if (lessThan(e, out[max - 1])) {
            j = max - 1;
        } else {
            continue;
        }
        while (j > 0 && lessThan(e, out[j - 1])) {
            out[j] = out[j - 1];
            --j;
        }
        out[j] = e;
    }
    return n;
}

size_t FrameStats::copy(FrameStatsEntry* out) const {
    size_t n = 0;
    for (size_t i = 0; i < capacity_ && n < used_; ++i) {
        if (slots_[i].used) out[n++] = slots_[i].entry;
    }
    return n;
}

void FrameStats::sort(FrameStatsEntry* entries, size_t count) { std::sort(entries, entries + count, lessThan); }

}  // namespace dash
