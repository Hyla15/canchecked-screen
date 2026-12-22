#pragma once

#include <cstdint>

#include "value_table.h"

namespace dash {

// The engine turns by itself from this RPM on, and it runs once it has done so for this long: the
// oil pressure, and the voltage after the starter motor, need a moment.
constexpr float kEngineRpm = 500;
constexpr uint32_t kEngineAfterMs = 5000;

enum class EngineState : uint8_t {
    Off,      // it stands still, or has only just started
    Runs,
    Unknown,  // no RPM comes in: it ran at the last one, or there has not been one
};

// Whether the engine runs, from the RPM in the value table: for what only means something then (the
// lowest values, a signal that is gone).
class EngineRun {
public:
    // Where the RPM is in the value table; -1: the profile has none, and it stays Unknown.
    void configure(int rpmSlot);
    // Forgets what came in: another profile, the demo.
    void reset();

    EngineState update(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs);
    EngineState state() const { return state_; }
    bool hasRpm() const { return slot_ >= 0; }

private:
    int slot_ = -1;
    EngineState state_ = EngineState::Unknown;
    bool turns_ = false;  // at the last RPM that came in, since turnsSinceMs_
    uint32_t turnsSinceMs_ = 0;
    bool runs_ = false;   // and for kEngineAfterMs by then
};

// Whether what is shown must make room for the pages (the Wi-Fi password), as the engine turns or
// may still do so: `rpm` is above 0, or it was when it stopped coming in and either other messages
// still come in (`busAlive`) or that is less than `unsureMs` ago.
bool mayStillTurn(const ValueReading& rpm, bool busAlive, uint32_t unsureMs);

}  // namespace dash
