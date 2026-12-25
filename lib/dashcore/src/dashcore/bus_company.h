#pragma once

#include <cstdint>

namespace dash {

// Whether another device than the dashboard acknowledges the ECU's frames, from what comes in while the dashboard only
// listens (dash::BusGuard). When nobody does, the ECU's controller sends one and the same frame again and again, as fast as the
// bus allows (dash::RepeatFilter tells those from new ones). When somebody does, the frames of all its messages come one
// after the other, each of them once.
//
// Whatever is neither of the two (few frames, errors, an ECU that keeps putting new data in the frame it repeats) says
// nothing: Unknown, and the dashboard then waits as long as with others on the bus.
class BusCompany {
public:
    enum class Who : uint8_t { Unknown, Nobody, Others };

    // Of a second: this many new frames at least, and this share of repeated ones at most, are of a bus with others on it.
    static constexpr uint32_t kFewNew = 5;
    static constexpr uint32_t kOthersPermille = 100;
    // So many of those seconds, and it is known for good. One can be of an ECU that begins, or stops, in the middle of it.
    static constexpr uint32_t kSureSeconds = 3;
    // At least this share is of a bus where nobody acknowledges.
    static constexpr uint32_t kNobodyPermille = 900;
    // And such a bus is full: a frame that is repeated takes 80 to 170 bits with what comes after it, so this is under half of
    // it. An ECU with only one message, and the same data in it all the time, does not get there.
    static constexpr uint32_t kFullBits = 400;

    // The dashboard begins to listen because something went wrong: whether anybody is there now has to show again. That
    // somebody was there before stays known: a device whose contact is bad too, or one that starts later.
    void trouble() { nobody_ = othersNow_ = false; }
    // Every second in which it only listened.
    void second(uint32_t bitrate, uint32_t newFrames, uint32_t repeats) {
        const uint64_t frames = uint64_t(newFrames) + repeats;
        if (newFrames >= kFewNew && uint64_t(repeats) * 1000 <= frames * kOthersPermille) {
            othersNow_ = true;
            if (others_ < kSureSeconds) ++others_;
        } else if (frames * kFullBits >= bitrate && uint64_t(repeats) * 1000 >= frames * kNobodyPermille) {
            nobody_ = true;
        }
    }
    Who who() const {
        if (others_ >= kSureSeconds) return Who::Others;
        return nobody_ && !othersNow_ ? Who::Nobody : Who::Unknown;
    }

private:
    uint32_t others_ = 0;  // seconds, ever on this bus
    bool nobody_ = false, othersNow_ = false;  // since it listens
};

}  // namespace dash
