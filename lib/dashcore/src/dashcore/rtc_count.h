#pragma once

// A count in RTC memory (RTC_NOINIT_ATTR): it survives a restart, a crash and the watchdog,
// but not a power-off. The magic word and the complement tell a count from the random RAM
// after a power-on.

#include <cstdint>

namespace dash {

struct RtcCount {
    static constexpr uint32_t kMagic = 0x5AFE3D0Cu;
    uint32_t magic;
    uint32_t count;
    uint32_t check;

    bool valid() const { return magic == kMagic && check == ~count; }
    void set(uint32_t n) {
        magic = kMagic;
        count = n;
        check = ~n;
    }
};

}  // namespace dash
