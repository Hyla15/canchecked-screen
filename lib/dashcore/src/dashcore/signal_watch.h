#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "engine_run.h"
#include "held_up.h"
#include "ms_time.h"
#include "value_table.h"

namespace dash {

// Which signals have stopped coming in while the engine runs, for the alarm that says so
// (display.json "signalLostAlert", dash::AlertEvaluator).
//
// Only a signal that used to come in can be lost: one that this ECU never sends, or sent a few
// times at the start, is not. A slow one gets three and a half of its own periods, however slow it
// is, so it does not come and go in between; the value table calls it stale sooner.
//
// Time in which nothing came in at all does not count for a signal: after a gap (a bad contact, the ECU that starts again) the
// slow ones have not had their turn yet. The same for time in which nobody looked (a page that took long to draw): only the
// newest reading of each signal is known, so what came in meanwhile, and when it did not, cannot be seen.
//
// Nor does time in which there was trouble on the bus (`excused`, dash::HeldUp): then nothing is said about a signal, or about all
// of them, that was not gone before. While only a part of the frames goes wrong, a part of the time counts.
//
// Messages that stop together are not old together: the one that had its turn first is, a moment before the others. So while
// nothing at all comes in, no signal is named before it is clear that not all of them are gone.
//
// All data can be gone too: nothing comes in any more. Then the RPM is gone as well, so what
// counts is whether the engine ran at the last one. Switching the ignition off can look exactly
// the same, so an alarm without an RPM has to end by itself (engineSure()).
class SignalWatch {
public:
    // The first `slots` values of the table come from the CAN bus, with the RPM in `rpmSlot` (-1:
    // none); the others say nothing about it. Another `source` (profile) starts again.
    void configure(size_t slots, int rpmSlot, uint32_t source);
    // Forgets what came in (the demo starts or ends). A value table that was cleared does the same.
    void reset();
    void update(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs, Excuse excused = Excuse::None);

    // The signal in `slot` is gone, while others still come in.
    bool lost(int slot) const;
    // Nothing comes in any more.
    bool allLost() const { return all_.late && engine_.state() != EngineState::Off; }
    // An RPM comes in that says the engine runs. False: it may have been switched off.
    bool engineSure() const { return engine_.state() == EngineState::Runs; }

    // A signal is known after this many readings.
    static constexpr uint8_t kKnownAfter = 4;
    // One that comes less often than this is not watched.
    static constexpr uint32_t kMaxPeriodMs = 60000;
    // Nothing at all for this long, or for three and a half times the usual time, is a silence of the whole bus.
    static constexpr uint32_t kSilentMs = 100;
    // An update that comes this long after the one before it did not see what happened in between.
    static constexpr uint32_t kBlindMs = 150;

private:
    struct Signal {
        uint8_t readings = 0;  // counted up to kKnownAfter
        uint32_t lastMs = 0;
        uint32_t periodMs = 0;
        uint32_t excusedMs = 0;  // since lastMs: nothing came in at all
        bool late = false;     // until the next reading
        ValueState seen = ValueState::Missing;  // what the table has in this update
        uint32_t seenMs = 0;

        // A reading of `atMs`; a longer time than `mostMs` since the one before it counts as that.
        void take(uint32_t atMs, uint32_t mostMs = kMaxPeriodMs);
        bool overdue(uint32_t nowMs, uint32_t staleAfterMs) const;
        void excuse(uint32_t gapMs, uint32_t nowMs, uint32_t staleAfterMs);
        // How long nothing had come in before `atMs`, when that was longer than usual; otherwise 0.
        uint32_t gapBefore(uint32_t atMs) const;
        // It should have come again by now.
        bool missedTurn(uint32_t nowMs) const { return msAge(nowMs, lastMs) > periodMs + periodMs / 2; }
    };

    std::vector<Signal> signals_;  // by slot
    Signal all_;                   // the newest reading of any of them
    EngineRun engine_;
    uint32_t source_ = 0;
    uint32_t lookedMs_ = 0;        // the last update
    bool looked_ = false;
};

}  // namespace dash
