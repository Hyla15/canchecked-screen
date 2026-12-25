#pragma once

#include <cstdint>

#include "ms_time.h"

namespace dash {

// What a signal that does not come in may say (dash::SignalWatch). All: nothing. Part: only after four times as long.
enum class Excuse : uint8_t { None, Part, All };

// Whether the values stay away because of trouble on the CAN bus, and not because the bus is silent: errors come in, or the ECU
// repeats an old frame as the dashboard only listens for a while (dash::BusGuard). That is no alarm ("No CAN data" is for a
// silent bus, dash::SignalWatch), and a short one is not worth a word: only after kSayAfterMs without values the screen says so.
//
// An error now and then on a wire that hangs loose is no trouble but a silent bus: it takes two looks of the last five to begin.
class HeldUp {
public:
    // The first wait of dash::BusGuard is 2 s, after a second in which it goes wrong: that one is over before.
    static constexpr uint32_t kSayAfterMs = 3500;
    // Nothing at all in so many looks: the bus is silent.
    static constexpr uint32_t kLooks = 5;
    // This share of the frames goes wrong: a message that does not come may be one of those.
    static constexpr uint32_t kRoughPermille = 100;

    // What happened since the last look.
    struct Seen {
        uint32_t fresh = 0;    // new frames
        uint32_t repeats = 0;  // the same frame again, in trouble
        uint32_t errors = 0;
        bool moves = false;    // the line went up and down, or frames came in that were not used (the bitrate detection)
    };

    // About every 100 ms.
    void look(uint32_t nowMs, const Seen& s) {
        rough_ = s.errors > 0 && uint64_t(s.errors) * 1000 >= uint64_t(kRoughPermille) * (uint64_t(s.errors) + s.fresh + s.repeats);
        // A new frame between many repeated ones is of the one message that the ECU keeps up to date: the others stay away.
        const bool repeats = s.repeats > s.fresh;
        const bool busy = repeats || (s.fresh == 0 && (s.errors > 0 || s.moves));
        busy_ = ((busy_ << 1) | uint32_t(busy)) & ((1u << kLooks) - 1);
        const bool twice = (busy_ & (busy_ - 1)) != 0;
        const bool was = held_;
        held_ = busy ? was || repeats || twice : was && s.fresh == 0 && busy_ != 0;
        if (held_ && !was) sinceMs_ = nowMs;
        if (held_ && msElapsed(nowMs, sinceMs_, kSayAfterMs)) long_ = true;
        if (!held_) long_ = false;
    }

    // While one in ten goes wrong a message or two can be among them, but not all of them, for seconds.
    Excuse excuse() const { return held_ ? Excuse::All : rough_ ? Excuse::Part : Excuse::None; }
    // No values for so long that the driver is told why.
    bool say() const { return long_; }

private:
    bool held_ = false, rough_ = false, long_ = false;
    uint32_t sinceMs_ = 0;  // held_
    uint32_t busy_ = 0;     // the last looks, one bit each: something happened on the bus, but no new frame
};

}  // namespace dash
