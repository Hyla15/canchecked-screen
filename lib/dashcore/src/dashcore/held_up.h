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
// An error now and then on a wire that hangs loose is no trouble but a silent bus. So once the values are away for half a second it
// only begins with repeated frames, or when something happens nearly all the time.
class HeldUp {
public:
    // The first wait of dash::BusGuard is 2 s, after a second in which it goes wrong: that one is over before.
    static constexpr uint32_t kSayAfterMs = 3500;
    // Nothing at all in so many looks: the bus is silent.
    static constexpr uint32_t kLooks = 5;
    // Nearly all the time: this many of the last ten looks.
    static constexpr int kMostLooks = 8;
    // After a silence this long the time without values begins again: the ECU was off.
    static constexpr uint32_t kLongSilenceMs = 5000;
    // This share of the frames goes wrong: a message that does not come may be one of those.
    static constexpr uint32_t kRoughPermille = 100;

    // What happened since the last look.
    struct Seen {
        uint32_t fresh = 0;    // new frames
        uint32_t repeats = 0;  // the same frame again, in trouble
        uint32_t errors = 0;
        bool moves = false;    // the line went up and down, or frames came in that were not used (the bitrate detection)
    };

    // About every 100 ms. `others`: another device acknowledges while the dashboard only listens (dash::BusCompany).
    void look(uint32_t nowMs, const Seen& s, bool others = false) {
        rough_ = s.fresh > 0 && s.errors > 0 &&
                 uint64_t(s.errors) * 1000 >= uint64_t(kRoughPermille) * (uint64_t(s.errors) + s.fresh + s.repeats);
        others_ = others;
        // A new frame between many repeated ones is of the one message that the ECU keeps up to date: the others stay away.
        const bool repeats = s.repeats > s.fresh;
        const bool busy = repeats || (s.fresh == 0 && (s.errors > 0 || s.moves));
        const bool justNow = !started_ || (fresh_ & kLast) != 0;
        busy_ = ((busy_ << 1) | uint32_t(busy)) & 1023u;
        fresh_ = ((fresh_ << 1) | uint32_t(s.fresh > 0)) & 1023u;
        int most = 0;
        for (uint32_t b = busy_; b != 0; b &= b - 1) ++most;
        held_ = busy ? held_ || repeats || justNow || most >= kMostLooks : held_ && s.fresh == 0 && (busy_ & kLast) != 0;

        if (busy || s.fresh > 0 || !started_) aliveMs_ = nowMs;
        const bool longSilence = msElapsed(nowMs, aliveMs_, kLongSilenceMs);
        if (longSilence) aliveMs_ = nowMs - kLongSilenceMs;  // so that it stays within the reach of msElapsed
        const bool few = rough_ && !others_;  // some of the values come in, now and then
        if (longSilence || (s.fresh > 0 && !busy && !few) || !started_) sinceMs_ = nowMs;
        started_ = true;
        long_ = (held_ || few) && (long_ || msElapsed(nowMs, sinceMs_, kSayAfterMs));
    }

    // While one in ten goes wrong a message or two can be among them, but not all of them, for seconds. That can last when somebody else
    // acknowledges; otherwise the dashboard soon only listens, and then nothing comes in.
    Excuse excuse() const { return held_ || (rough_ && !others_) ? Excuse::All : rough_ ? Excuse::Part : Excuse::None; }
    // No values for so long that the driver is told why.
    bool say() const { return long_; }

private:
    static constexpr uint32_t kLast = (1u << kLooks) - 1;

    bool started_ = false, held_ = false, rough_ = false, others_ = false, long_ = false;
    uint32_t sinceMs_ = 0;  // the last values, or the end of a long silence
    uint32_t aliveMs_ = 0;  // the last time that anything happened
    uint32_t busy_ = 0;     // the last ten looks, one bit each: something happened on the bus, but no new frame
    uint32_t fresh_ = 0;    // and: a new frame
};

}  // namespace dash
