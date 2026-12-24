#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "log_format.h"

// What goes into a log (display.json "log") and how it gets from the task that has the values to the one that
// writes them.

namespace dash {

struct ScreenConfig;
struct ProfileRuntime;

struct LogConfig {
    static constexpr uint8_t kMostRate = 20, kMostMB = 8, kMostMinutes = 30;

    bool automatic = true;            // JSON "auto": keeps the last minutes of every drive
    uint8_t minutes = 15;             // 5, 15 or 30
    uint8_t rate = 10;                // samples a second
    uint8_t maxMB = 4;                // of the recorded and saved logs together
    bool touch = true;                // a finger held on the screen sets a mark, or records
    std::vector<std::string> values;  // their keys, at most kMaxLogValues; empty: those of the value list

    uint32_t windowMs() const { return minutes * 60u * 1000u; }
    size_t maxBytes() const { return size_t(maxMB) * 1024 * 1024; }
    bool operator==(const LogConfig& o) const {
        return automatic == o.automatic && minutes == o.minutes && rate == o.rate && maxMB == o.maxMB && touch == o.touch && values == o.values;
    }
    bool operator!=(const LogConfig& o) const { return !(*this == o); }
};

// The values of a log: where they are in the value table, and what the file says about them.
struct LogPlan {
    std::vector<int> slots;
    LogHead head;
};
// What the profile does not have is left out; so is what a value is shown in: a log has its own unit.
LogPlan planLog(const ScreenConfig& screen, const ProfileRuntime& profile);

struct LogSample {
    uint32_t ms = 0;
    uint32_t plan = 0;    // which LogPlan, by number; 0: nothing was kept from `ms` until `toMs`, the ring was full
    uint32_t toMs = 0;
    float values[kMaxLogValues];
};

// From the one task that puts samples in to the one that takes them out; neither waits.
class LogRing {
public:
    LogRing(LogSample* store, uint32_t count) : store_(store), count_(count) {}

    // False: full. When there is room again, the first one says from when until when.
    bool put(const LogSample& s) {
        const uint32_t head = head_.load(std::memory_order_relaxed);
        const uint32_t used = head - tail_.load(std::memory_order_acquire);
        if (used + (losing_ ? 2 : 1) > count_) {
            if (!losing_) lostFrom_ = lastMs_;
            losing_ = true;
            lastMs_ = s.ms;
            return false;
        }
        uint32_t at = head;
        if (losing_) {
            LogSample& gap = store_[at++ % count_];
            gap.ms = lostFrom_;
            gap.plan = 0;
            gap.toMs = s.ms;
            losing_ = false;
        }
        store_[at++ % count_] = s;
        lastMs_ = s.ms;
        head_.store(at, std::memory_order_release);
        return true;
    }
    // The oldest one, until pop(); nullptr without any.
    const LogSample* front() const {
        const uint32_t tail = tail_.load(std::memory_order_relaxed);
        return tail == head_.load(std::memory_order_acquire) ? nullptr : &store_[tail % count_];
    }
    void pop() { tail_.store(tail_.load(std::memory_order_relaxed) + 1, std::memory_order_release); }
    uint32_t size() const { return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire); }

private:
    LogSample* store_;
    uint32_t count_;
    std::atomic<uint32_t> head_{0}, tail_{0};
    bool losing_ = false;  // these three: of the task that puts
    uint32_t lostFrom_ = 0, lastMs_ = 0;
};

}  // namespace dash
