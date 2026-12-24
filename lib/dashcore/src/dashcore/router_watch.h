#pragma once

#include <cstdint>

#include "ms_time.h"

// Whether the router of a network that was joined still knows the dashboard. A router that starts again at once goes on sending
// its beacons, so the radio notices nothing: the dashboard says "connected" and nobody can reach it. So once in a while it asks
// for the address of the router (ARP), which every router answers.
namespace dash {

class RouterWatch {
public:
    static constexpr uint32_t kEveryMs = 60000;  // after an answer
    static constexpr uint32_t kAgainMs = 1000;   // while there is none
    static constexpr uint8_t kMostTries = 10;

    enum class Do : uint8_t {
        Nothing,
        Forget,  // the address that is known, and ask for it
        Ask,     // once more
        Lost,    // it does not answer any more: join again
    };

    // A network was joined.
    void joined(uint32_t nowMs) {
        lastMs_ = nowMs;
        tries_ = 0;
        answered_ = false;
    }

    // What to do now. `known`: whether the address of the router is known; only looked at after a question.
    template <class Known>
    Do next(uint32_t nowMs, Known known) {
        if (!msElapsed(nowMs, lastMs_, tries_ == 0 ? kEveryMs : kAgainMs)) return Do::Nothing;
        lastMs_ = nowMs;
        if (tries_ > 0 && known()) {
            tries_ = 0;
            answered_ = true;
            return Do::Nothing;
        }
        if (tries_ < kMostTries) return tries_++ == 0 ? Do::Forget : Do::Ask;
        tries_ = 0;
        // One that never answered since it was joined does not do that: joining again would not help.
        return answered_ ? Do::Lost : Do::Nothing;
    }

private:
    uint32_t lastMs_ = 0;
    uint8_t tries_ = 0;
    bool answered_ = false;
};

}  // namespace dash
