#include "sim_schedule.h"

#include "ms_time.h"

namespace dash {
namespace sim {

uint32_t frameBitsWorstCase(bool ext, uint8_t dlc) {
    if (dlc > 8) dlc = 8;
    // SOF up to the end of the CRC is stuffed: a stuff bit after every 4 equal bits at worst.
    const uint32_t stuffed = (ext ? 54u : 34u) + 8u * dlc;
    const uint32_t fixed = (ext ? 67u : 47u) + 8u * dlc;  // with delimiters, ACK, EOF, gap
    return fixed + (stuffed - 1) / 4;
}

void Schedule::reset(const std::vector<uint16_t>& periodsMs, uint32_t nowMs) {
    period_ = periodsMs;
    due_.assign(period_.size(), nowMs);
    const size_t n = period_.size();
    for (size_t i = 0; i < n; ++i) due_[i] = nowMs + uint32_t(uint64_t(period_[i]) * i / n);
    cursor_ = 0;
}

void Schedule::setPeriod(size_t index, uint16_t periodMs, uint32_t nowMs) {
    if (index >= period_.size()) return;
    period_[index] = periodMs;
    due_[index] = nowMs + periodMs;
}

int Schedule::nextDue(uint32_t nowMs) {
    const size_t n = period_.size();
    for (size_t k = 0; k < n; ++k) {
        const size_t i = (cursor_ + k) % n;
        if (period_[i] == 0 || !msReached(nowMs, due_[i])) continue;
        due_[i] += period_[i];
        if (msSince(nowMs, due_[i]) >= 0) due_[i] = nowMs + period_[i];  // still behind: a stall
        cursor_ = i + 1;
        return int(i);
    }
    return -1;
}

}  // namespace sim
}  // namespace dash
