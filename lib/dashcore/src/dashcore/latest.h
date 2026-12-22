#pragma once

#include <atomic>
#include <cstdint>

namespace dash {

// The newest of something that one task makes and one other task takes, on whatever core they run.
// Neither ever waits for the other: each has a copy of its own, and they exchange theirs for the
// third one. What was not taken in time is replaced by what is newer.
template <typename T>
class Latest {
public:
    // The task that makes it.
    void put(const T& value) {
        copies_[writing_] = value;
        writing_ = between_.exchange(uint8_t(writing_ | kNew), std::memory_order_acq_rel) & kCopy;
    }

    // The task that takes it. False: nothing new since the last time.
    bool take(T& out) {
        if ((between_.load(std::memory_order_relaxed) & kNew) == 0) return false;
        reading_ = between_.exchange(reading_, std::memory_order_acq_rel) & kCopy;
        out = copies_[reading_];
        return true;
    }

private:
    static constexpr uint8_t kCopy = 3, kNew = 4;

    T copies_[3] = {};
    std::atomic<uint8_t> between_{1};
    uint8_t writing_ = 0;  // only used by the task that makes it
    uint8_t reading_ = 2;  // and by the one that takes it
};

}  // namespace dash
