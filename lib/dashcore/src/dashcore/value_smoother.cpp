#include "value_smoother.h"

#include "ms_time.h"

namespace dash {

void ValueSmoother::setInterval(uint32_t ms) {
    intervalMs_ = ms;
    reset();
}

void ValueSmoother::reset() {
    sum_ = 0;
    count_ = 0;
    lastEmitMs_ = 0;
    emitted_ = false;
    shown_ = ValueReading{};
}

bool ValueSmoother::feed(const ValueReading& in, uint32_t nowMs) {
    if (intervalMs_ == 0) {
        shown_ = in;
        emitted_ = true;
        return true;
    }

    if (in.state != ValueState::Fresh) {
        sum_ = 0;
        count_ = 0;
        const bool changed = !emitted_ || in.state != shown_.state;
        if (changed) {
            shown_ = in;
            emitted_ = true;
            lastEmitMs_ = nowMs;
        }
        return changed;
    }

    sum_ += double(in.value);
    ++count_;

    // First value after "--": show it straight away.
    if (!emitted_ || shown_.state != ValueState::Fresh) {
        shown_ = in;
        emitted_ = true;
        lastEmitMs_ = nowMs;
        sum_ = 0;
        count_ = 0;
        return true;
    }

    if (!msElapsed(nowMs, lastEmitMs_, intervalMs_)) return false;

    shown_.state = ValueState::Fresh;
    shown_.value = float(sum_ / double(count_));
    shown_.ageMs = in.ageMs;
    lastEmitMs_ = nowMs;
    sum_ = 0;
    count_ = 0;
    return true;
}

}  // namespace dash
