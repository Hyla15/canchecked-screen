#pragma once

#include <Arduino.h>

#include <string>

#include "can_driver.h"

// Automatic bitrate detection: try each candidate bitrate briefly in listen-only mode
// (never disturbs the bus) until error-free frames arrive.
//
// Limitation: in listen-only mode the dashboard does not ACK. When the dashboard and the
// ECU are the only two nodes, nobody ACKs, so the ECU's frames end in ACK errors and no
// clean frame is ever received until the ECU is error passive (docs/hardware.md). When detection
// fails, the caller goes on at the bitrate it had, listening first (see can_task.cpp and
// dash::BusGuard).
namespace bitrate {

// The usual ECU bitrates, most common first; 125k last (older or slow buses).
constexpr uint32_t kCandidates[] = {500000, 1000000, 250000, 125000};
constexpr size_t kMaxProbes = sizeof(kCandidates) / sizeof(kCandidates[0]);

struct Probe {
    uint32_t bitrate = 0;
    uint32_t frames = 0;
    CanDriver::Counters counters;
    bool started = false;
};

struct Result {
    bool found = false;
    uint32_t bitrate = 0;
    Probe probes[kMaxProbes];
    size_t probeCount = 0;
};

// Probes each candidate for up to `windowMs`. A candidate wins with at least `minFrames`
// frames and zero bus errors. Leaves the driver stopped. Calls `meanwhile` about every 10 ms: this
// can take more than a second.
Result detect(CanDriver& driver, int txPin, int rxPin, void (*meanwhile)(), uint32_t windowMs = 300,
              uint32_t minFrames = 5);

// One probe as a line of text ("500 kbit/s: 12 frames, 0 errors (bit 0, ...)").
std::string describe(const Probe& p);

void print(const Result& r, Print& out);

}  // namespace bitrate
