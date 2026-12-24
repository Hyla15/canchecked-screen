#pragma once

#include <algorithm>
#include <cstdint>

#include "ms_time.h"

// Whether the router of a network that was joined still knows the dashboard. A router that starts again at once goes on sending
// its beacons, so the radio notices nothing: the dashboard says "connected" and nobody can reach it. Whatever comes in from that
// network shows that the connection works. When nothing did for a while, the dashboard asks for the address of the router (ARP),
// which every router answers. When joining again brings nothing in either, the next time comes later and later.
namespace dash {

class RouterWatch {
public:
    static constexpr uint32_t kFirstMs = 3000;   // after joining
    static constexpr uint32_t kEveryMs = 20000;  // after something came in
    static constexpr uint32_t kAgainMs = 1000;   // while nothing does
    static constexpr uint8_t kMostTries = 10;
    static constexpr uint8_t kMostInVain = 7;    // 20 s doubled so often, less one: 21 minutes

    enum class Do : uint8_t {
        Nothing,
        Ask,
        Lost,  // nothing comes in any more: join again
    };

    // A network was joined; `received`: how many packets came in from networks so far (it goes round).
    void joined(uint32_t nowMs, uint32_t received) {
        lastMs_ = nowMs;
        received_ = received;
        tries_ = 0;
        waitMs_ = inVain_ == 0 ? kFirstMs : kEveryMs << (inVain_ - 1);
    }

    // What to do now.
    Do next(uint32_t nowMs, uint32_t received) {
        if (received != received_) {
            received_ = received;
            lastMs_ = nowMs;
            tries_ = 0;
            waitMs_ = kEveryMs;
            inVain_ = 0;
            return Do::Nothing;
        }
        if (!msElapsed(nowMs, lastMs_, tries_ == 0 ? waitMs_ : kAgainMs)) return Do::Nothing;
        lastMs_ = nowMs;
        if (tries_ < kMostTries) {
            ++tries_;
            return Do::Ask;
        }
        tries_ = 0;
        inVain_ = std::min<uint8_t>(inVain_ + 1, kMostInVain);
        return Do::Lost;
    }

private:
    uint32_t lastMs_ = 0;
    uint32_t received_ = 0;
    uint32_t waitMs_ = kFirstMs;
    uint8_t tries_ = 0;
    uint8_t inVain_ = 0;  // so often lost in a row, with nothing that came in after joining
};

}  // namespace dash
