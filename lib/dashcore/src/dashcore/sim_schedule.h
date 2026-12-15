#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// When the bench simulator sends which message, and how much of the bus that takes.
namespace dash {
namespace sim {

// Bits one classic CAN data frame takes on the bus, the 3-bit gap after it included, with
// the most stuff bits it can need. Standard frames: 47 + 8 * dlc plus up to 24 stuff bits.
uint32_t frameBitsWorstCase(bool ext, uint8_t dlc);

// The share of the bus (1.0 = full) that `framesPerSecond` frames of `bitsPerFrame` take.
inline double busShare(double framesPerSecond, uint32_t bitsPerFrame, uint32_t bitrate) {
    return bitrate ? framesPerSecond * bitsPerFrame / double(bitrate) : 0.0;
}

// Due times of a set of messages, each with its own period. Times are millis() stamps,
// compared with dash::msSince, so the schedule keeps working across the 49-day wrap-around.
class Schedule {
public:
    // `periodsMs[i]` for message i; a period of 0 never comes due. The first frames are
    // spread over each period, so messages with the same period do not all go at once.
    void reset(const std::vector<uint16_t>& periodsMs, uint32_t nowMs);

    void setPeriod(size_t index, uint16_t periodMs, uint32_t nowMs);
    uint16_t period(size_t index) const { return index < period_.size() ? period_[index] : 0; }
    size_t size() const { return period_.size(); }

    // The next message that is due at `nowMs`, or -1 when none is. Its next due time moves
    // on by one period; one that has fallen more than a period behind (a stall) starts
    // afresh from `nowMs` instead of sending a burst to catch up. Due messages come out in
    // turn, so a busy schedule does not starve the last ones.
    int nextDue(uint32_t nowMs);

private:
    std::vector<uint32_t> due_;
    std::vector<uint16_t> period_;
    size_t cursor_ = 0;
};

}  // namespace sim
}  // namespace dash
