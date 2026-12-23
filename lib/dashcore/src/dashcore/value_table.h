#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace dash {

// Freshness of a value as seen by a reader.
enum class ValueState : uint8_t {
    Missing,  // never written (or cleared): show "--"
    Stale,    // written, but older than the stale limit: show "--"
    Fresh,
};

struct ValueReading {
    ValueState state = ValueState::Missing;
    float value = 0.0f;
    uint32_t ageMs = 0;  // only meaningful when state != Missing
    uint32_t atMs = 0;   // when it was written, likewise
    uint32_t periodMs = 0;  // about the time between two of them; 0: not known yet
};

// The time between two readings, smoothed: `period` so far (0: not known yet) and the `gap`
// before the newest one. A shorter gap counts for half, so after a drop-out the period is soon
// right again; a longer one (lost frames) for an eighth.
uint32_t smoothedPeriod(uint32_t period, uint32_t gap);

// Table of current values, one slot per decoded signal or logical channel.
//
// Thread safety: exactly one writer task (the CAN task) and any number of reader tasks
// (display, web). Each slot is protected by a sequence lock, so writers never block and
// readers retry on the rare torn read. Writes from more than one task are not allowed.
class ValueTable {
public:
    explicit ValueTable(size_t capacity);

    size_t capacity() const { return capacity_; }

    // Writer side. `nowMs` is the receive time (millis); wrap-around is handled.
    void set(size_t slot, float value, uint32_t nowMs);
    void clear(size_t slot);
    void clearAll();
    // Now and then: forgets what did not come in for weeks, before its stamp comes round again and it looks like new (ms_time.h).
    void forgetOld(uint32_t nowMs);
    static constexpr uint32_t kForgetAfterMs = 24u * 24 * 3600 * 1000;  // 24 days

    // Reader side. Values older than `staleAfterMs` are reported as Stale; a value that comes
    // slowly (a temperature 5 times a second, or once) only after three and a half of its own
    // periods, so one or two lost frames do not blank it, but never later than
    // kMaxStaleAfterMs. A value written just after `nowMs` (the writer was quicker than the reader) is fresh.
    ValueReading read(size_t slot, uint32_t nowMs, uint32_t staleAfterMs) const;

    static constexpr uint32_t kMaxStaleAfterMs = 3000;

private:
    struct Slot {
        std::atomic<uint32_t> seq{0};        // odd while a write is in progress
        std::atomic<uint32_t> valueBits{0};  // float stored as bits
        std::atomic<uint32_t> timestampMs{0};
        std::atomic<uint32_t> periodMs{0};   // about the time between two writes; 0: not known yet
        std::atomic<bool> valid{false};
    };

    size_t capacity_;
    std::unique_ptr<Slot[]> slots_;
};

}  // namespace dash
