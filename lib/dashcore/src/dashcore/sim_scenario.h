#pragma once

#include <cstddef>
#include <cstdint>

#include "channels.h"

// The bench simulator's scenarios (docs/simulator.md): the value of every channel, in the
// dashboard's units, as a plain function of the time since the scenario started.
namespace dash {
namespace sim {

enum class Scenario : uint8_t {
    Idle,     // warm engine at idle, small variation
    Sweep,    // RPM slowly from idle to above the shift RPM and back
    Drive,    // everything moving, like the mock server
    Warmup,   // cold start: coolant and oil from 20 °C to working temperature
    Alerts,   // coolant too hot, oil pressure too low, battery too low, in turn
    Flags,    // each named bit of the bit-mask signals on in turn
    Limits,   // one value at a time outside its plausible range
    Dropout,  // drive, and every 20 s one message stays away for 5 s
    Fixed,    // the values given with `set`; idle for the others
    Count
};

constexpr size_t kScenarioCount = size_t(Scenario::Count);

const char* scenarioName(Scenario s);
bool scenarioFromName(const char* name, Scenario& out);  // case-insensitive

// Sweep: RPM goes from kSweepLowRpm to kSweepHighRpm and back in kSweepPeriodMs. The high
// end is above the shift lights' default shift RPM (6500).
constexpr double kSweepLowRpm = 900;
constexpr double kSweepHighRpm = 7800;
constexpr uint32_t kSweepPeriodMs = 20000;

// Alerts: three phases of kAlertPhaseMs (coolant, oil pressure, battery); in each the value
// moves to its extreme in the first 5 s, stays there 2 s and is normal for the last 3 s.
constexpr uint32_t kAlertPhaseMs = 10000;
constexpr double kAlertCltHot = 125;       // °C, from 95
constexpr double kAlertOilPressLow = 0;    // kPa, from 300
constexpr double kAlertBattLow = 10.5;     // V, from 13.8

// Flags: the next named bit every kFlagStepMs.
constexpr uint32_t kFlagStepMs = 2000;

// Limits: each channel in turn is above its plausible range for kLimitsOutMs out of every
// kLimitsStepMs.
constexpr uint32_t kLimitsStepMs = 8000;
constexpr uint32_t kLimitsOutMs = 4000;

// Dropout: in every kDropoutCycleMs the last kDropoutMs one message (in turn) is not sent.
constexpr uint32_t kDropoutCycleMs = 20000;
constexpr uint32_t kDropoutMs = 5000;

// Every channel's value `tMs` after the scenario started. `fixed` (may be null) holds the
// values given with `set` for the Fixed scenario; NaN = not given (the idle value).
void scenarioValues(Scenario s, uint32_t tMs, const double* fixed, double out[kChannelCount]);

// The channel the Limits scenario has out of range at `tMs`, or Channel::Count.
Channel limitsChannel(uint32_t tMs);

// The message (index) the Dropout scenario leaves out at `tMs`, or -1.
int droppedMessage(Scenario s, uint32_t tMs, size_t messageCount);

// The bit pattern of a bit-mask signal in the Flags scenario: of the bits in `namedBits`,
// one at a time, the next every kFlagStepMs. 0 when `namedBits` is 0.
uint64_t flagPattern(uint64_t namedBits, uint32_t tMs);

}  // namespace sim
}  // namespace dash
