#include "bitrate_detect.h"

#include "dashcore/ms_time.h"

namespace bitrate {

namespace {

constexpr uint32_t kSilentMs = 300;    // a bus on which nothing happens
constexpr uint32_t kMostMs = 1500;     // and one on which nothing is good
constexpr uint32_t kFramesMs = 3500;   // for a bitrate at which good frames came in: the next ones decide

}  // namespace

Result detect(CanDriver& driver, int txPin, int rxPin, uint32_t first, size_t& at, void (*meanwhile)()) {
    using Verdict = dash::BitrateProbe::Verdict;
    uint32_t bitrates[dash::kMostBitrates];
    Result r;
    r.probeCount = dash::bitratesToTry(first, bitrates);
    const uint32_t startMs = millis();
    for (size_t tried = 0;; ++tried, at = (at + 1) % r.probeCount) {
        at %= r.probeCount;
        r.rounds = tried / r.probeCount;
        r.bitrate = bitrates[at];
        if (tried > 0 && dash::msElapsed(millis(), startMs, kMostMs)) return r;
        Probe& p = r.probes[at];
        p = Probe{};
        p.bitrate = r.bitrate;
        p.started = driver.start(txPin, rxPin, p.bitrate, /*listenOnly=*/true);
        if (!p.started) {
            if (tried + 1 >= r.probeCount) return r;  // the controller does not work at all
            continue;
        }
        driver.resetCounters();

        const uint32_t t0 = millis();
        dash::BitrateProbe probe(t0);
        Verdict v = Verdict::Listen;
        while (v == Verdict::Listen) {
            dash::CanFrame f;
            driver.receive(f, pdMS_TO_TICKS(10));  // counted by the driver; only the wait is of use here
            meanwhile();
            p.counters = driver.counters();
            p.frames = p.counters.rxFrames;
            const uint32_t now = millis();
            v = probe.look(now, p.frames, p.counters.busErrors);
            if (dash::msElapsed(now, t0, p.frames > 0 ? kFramesMs : kSilentMs)) break;
        }
        driver.stop();
        r.noisy = v == Verdict::RightNoisy;
        r.found = r.noisy || v == Verdict::Right;
        r.silent = probe.silent();
        if (r.found || r.silent) return r;
    }
}

std::string describe(const Probe& p) {
    char line[160];
    if (!p.started) {
        snprintf(line, sizeof line, "%4lu kbit/s: driver start failed", (unsigned long)(p.bitrate / 1000));
    } else {
        snprintf(line, sizeof line, "%4lu kbit/s: %lu frames, %lu errors (%s)", (unsigned long)(p.bitrate / 1000),
                 (unsigned long)p.frames, (unsigned long)p.counters.busErrors,
                 dash::busErrorKindsText(p.counters.kinds).c_str());
    }
    return line;
}

}  // namespace bitrate
