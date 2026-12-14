#include "bitrate_detect.h"

#include "dashcore/ms_time.h"

namespace bitrate {

Result detect(CanDriver& driver, int txPin, int rxPin, uint32_t windowMs, uint32_t minFrames) {
    Result r;
    for (uint32_t candidate : kCandidates) {
        if (r.probeCount >= kMaxProbes) break;
        Probe& p = r.probes[r.probeCount++];
        p.bitrate = candidate;

        p.started = driver.start(txPin, rxPin, candidate, /*listenOnly=*/true);
        if (!p.started) continue;
        driver.resetCounters();

        const uint32_t t0 = millis();
        dash::CanFrame f;
        while (!dash::msElapsed(millis(), t0, windowMs)) {
            if (driver.receive(f, pdMS_TO_TICKS(10))) ++p.frames;
            // Stop early once the evidence is clear either way.
            const CanDriver::Counters c = driver.counters();
            if (c.busErrors > 20) break;
            if (p.frames >= minFrames * 4 && c.busErrors == 0) break;
        }
        p.counters = driver.counters();
        driver.stop();

        if (p.frames >= minFrames && p.counters.busErrors == 0) {
            r.found = true;
            r.bitrate = candidate;
            break;
        }
    }
    return r;
}

std::string describe(const Probe& p) {
    char line[112];
    if (!p.started) {
        snprintf(line, sizeof line, "%4lu kbit/s: driver start failed", (unsigned long)(p.bitrate / 1000));
    } else {
        snprintf(line, sizeof line, "%4lu kbit/s: %lu frames, %lu errors (bit %lu, stuff %lu, form %lu, ack %lu)",
                 (unsigned long)(p.bitrate / 1000), (unsigned long)p.frames, (unsigned long)p.counters.busErrors,
                 (unsigned long)p.counters.bitErrors, (unsigned long)p.counters.stuffErrors,
                 (unsigned long)p.counters.formErrors, (unsigned long)p.counters.ackErrors);
    }
    return line;
}

void print(const Result& r, Print& out) {
    for (size_t i = 0; i < r.probeCount; ++i) out.printf("  %s\n", describe(r.probes[i]).c_str());
    if (r.found) {
        out.printf("  -> detected %lu kbit/s\n", (unsigned long)(r.bitrate / 1000));
    } else {
        out.println("  -> no clean frames (silent bus, or only two nodes so nobody ACKs)");
    }
}

}  // namespace bitrate
