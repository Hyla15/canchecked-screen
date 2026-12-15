#include "heartbeat.h"

#include "ms_time.h"

namespace dash {

namespace {
void raise(std::atomic<uint32_t>& a, uint32_t v) {
    uint32_t cur = a.load(std::memory_order_relaxed);
    while (v > cur && !a.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {
    }
}
}  // namespace

void Heartbeat::beat(uint32_t nowMs) {
    if (started_.exchange(true, std::memory_order_relaxed)) {
        const uint32_t gap = msAge(nowMs, last_.load(std::memory_order_relaxed));
        raise(maxGap_, gap);
        raise(windowMax_, gap);
    }
    last_.store(nowMs, std::memory_order_relaxed);
}

uint32_t Heartbeat::sinceLastMs(uint32_t nowMs) const {
    return started_.load(std::memory_order_relaxed) ? msAge(nowMs, last_.load(std::memory_order_relaxed)) : 0;
}

}  // namespace dash
