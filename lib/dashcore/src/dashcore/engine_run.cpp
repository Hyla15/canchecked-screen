#include "engine_run.h"

#include "ms_time.h"

namespace dash {

void EngineRun::configure(int rpmSlot) {
    if (rpmSlot != slot_) reset();
    slot_ = rpmSlot;
}

void EngineRun::reset() {
    state_ = EngineState::Unknown;
    turns_ = runs_ = false;
}

EngineState EngineRun::update(const ValueTable& table, uint32_t nowMs, uint32_t staleAfterMs) {
    const ValueReading rpm = slot_ >= 0 ? table.read(size_t(slot_), nowMs, staleAfterMs) : ValueReading{};
    switch (rpm.state) {
        case ValueState::Missing:
            reset();
            break;
        case ValueState::Stale:
            state_ = runs_ ? EngineState::Unknown : EngineState::Off;
            break;
        case ValueState::Fresh: {
            const bool turns = rpm.value >= kEngineRpm;
            if (turns && !turns_) turnsSinceMs_ = nowMs;
            turns_ = turns;
            runs_ = turns && (runs_ || msElapsed(nowMs, turnsSinceMs_, kEngineAfterMs));
            state_ = runs_ ? EngineState::Runs : EngineState::Off;
            break;
        }
    }
    return state_;
}

bool mayStillTurn(const ValueReading& rpm, bool busAlive, uint32_t unsureMs) {
    if (rpm.state == ValueState::Missing || !(rpm.value > 0)) return false;
    return rpm.state == ValueState::Fresh || busAlive || rpm.ageMs < unsureMs;
}

}  // namespace dash
