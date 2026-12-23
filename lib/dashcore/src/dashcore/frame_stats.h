#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include "can_frame.h"

namespace dash {

// Statistics for one CAN identifier, as shown in the sniffer and the serial summary.
struct FrameStatsEntry {
    uint32_t id = 0;
    bool extended = false;
    uint8_t dlc = 0;
    uint8_t data[8] = {};
    uint32_t lastMs = 0;     // time of the last frame
    uint32_t total = 0;      // frames since start (or reset)
    float rateHz = 0.0f;     // frames per second over the last window
};

// Per-ID frame counters with a fixed capacity (open addressing, no allocation after
// construction). Not thread-safe: the owner must serialise access.
class FrameStats {
public:
    // `capacity` is rounded up to a power of two.
    explicit FrameStats(size_t capacity = 128, uint32_t windowMs = 1000);

    void record(const CanFrame& frame);

    // Closes the rate window when it has elapsed. Call regularly (e.g. every 100 ms).
    void tick(uint32_t nowMs);

    void reset();

    size_t size() const { return used_; }
    size_t most() const { return capacity_ / 4 * 3; }  // IDs that fit: probing stays short
    uint32_t untracked() const { return untracked_; }  // frames of IDs that did not fit

    // Copies the `max` lowest entries, sorted by (extended, id). Returns the number copied. For a few of them.
    size_t snapshot(FrameStatsEntry* out, size_t max) const;
    // Copies all of them as they come, most() at most: quick, as whoever counts has to wait meanwhile. sort() can be
    // done after that.
    size_t copy(FrameStatsEntry* out) const;
    static void sort(FrameStatsEntry* entries, size_t count);

private:
    struct Slot {
        FrameStatsEntry entry;
        uint32_t windowCount = 0;
        bool used = false;
    };

    Slot* find(uint32_t id, bool extended, bool insert);

    size_t capacity_;
    size_t mask_;
    std::unique_ptr<Slot[]> slots_;
    size_t used_ = 0;
    uint32_t untracked_ = 0;
    uint32_t windowMs_;
    uint32_t windowStartMs_ = 0;
    bool windowStarted_ = false;
};

}  // namespace dash
