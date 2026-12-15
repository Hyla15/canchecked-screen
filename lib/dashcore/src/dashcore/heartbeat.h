#pragma once

// How long a task's loop went without coming round: the measure for the task watchdog's
// timeout. The loop calls beat() each round; any task may read.

#include <atomic>
#include <cstdint>

namespace dash {

class Heartbeat {
public:
    void beat(uint32_t nowMs);

    // The longest time between two beats since the first one.
    uint32_t maxGapMs() const { return maxGap_.load(std::memory_order_relaxed); }
    // The longest since the last call of this (for `stats`), and starts a new window.
    uint32_t takeWindowMaxMs() { return windowMax_.exchange(0, std::memory_order_relaxed); }
    // How long ago the last beat was; 0 before the first.
    uint32_t sinceLastMs(uint32_t nowMs) const;

private:
    std::atomic<uint32_t> last_{0};
    std::atomic<bool> started_{false};
    std::atomic<uint32_t> maxGap_{0};
    std::atomic<uint32_t> windowMax_{0};
};

}  // namespace dash
