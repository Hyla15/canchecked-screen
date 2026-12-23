#pragma once

#include <Arduino.h>

#include <string>

#include "can_driver.h"
#include "dashcore/bitrate_probe.h"

// Automatic bitrate detection: listens at one bitrate after the other, in listen-only mode (never
// disturbs the bus), until good frames say which it is (dash::BitrateProbe).
//
// It goes round more than once: in listen-only mode the dashboard does not ACK, so when it and the ECU are
// the only two nodes the ECU's frames end in errors until the ECU is error passive (docs/hardware.md). A bus
// that is silent gets no other bitrate: nothing would be learnt from it. The caller then listens at the one
// that was tried last, and comes back at the first error.
namespace bitrate {

struct Probe {
    uint32_t bitrate = 0;
    uint32_t frames = 0;
    CanDriver::Counters counters;
    bool started = false;
};

struct Result {
    bool found = false;
    uint32_t bitrate = 0;
    bool noisy = false;     // found, but frames keep going wrong: not the moment to acknowledge
    bool silent = false;    // not found, as nothing came in at all
    size_t rounds = 0;      // how often it went past all of them
    Probe probes[dash::kMostBitrates];  // the last one at each bitrate
    size_t probeCount = 0;
};

// Begins at place `at` of the bitrates to try, of which `first` is the most likely; leaves in `at` where to go
// on the next time. `bitrate` of the result is the one to use, also when none was found. Leaves the driver
// stopped. Calls `meanwhile` about every 10 ms: this can take a few seconds.
Result detect(CanDriver& driver, int txPin, int rxPin, uint32_t first, size_t& at, void (*meanwhile)());

// One probe as a line of text ("500 kbit/s: 12 frames, 0 errors (bit 0, ...)").
std::string describe(const Probe& p);

}  // namespace bitrate
