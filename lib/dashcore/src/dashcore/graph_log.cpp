#include "graph_log.h"

#include <algorithm>
#include <cmath>

namespace dash {
namespace {

constexpr uint32_t kPauseMs = 500;  // longer without a look at it: nobody knows what it was
constexpr double kRoom = 0.08;      // above and below, of what there is
constexpr double kParts = 5;        // of the scale, at least, in round steps

// The smallest of 1, 2 and 5 times a power of ten that is `v` or more.
double roundStep(double v) {
    const double ten = std::pow(10.0, std::floor(std::log10(v)));
    for (const double by : {1.0, 2.0, 5.0}) {
        if (by * ten >= v * (1 - 1e-6)) return by * ten;
    }
    return 10 * ten;
}

}  // namespace

void GraphLog::begin(GraphColumn* memory, size_t columns, uint32_t spanMs) {
    memory_ = memory;
    columns_ = memory == nullptr ? 0 : columns;
    columnUs_ = columns_ == 0 ? 0 : uint32_t(uint64_t(spanMs) * 1000 / columns_);
    clear();
}

void GraphLog::clear() {
    std::fill(memory_, memory_ + columns_, GraphColumn{});
    now_ = GraphColumn{};
    first_ = 0;
    intoUs_ = 0;
    started_ = false;
    ++moves_;
}

void GraphLog::push(const GraphColumn& c) {
    memory_[first_] = c;
    first_ = (first_ + 1) % columns_;
}

bool GraphLog::add(const ValueReading& now, uint32_t nowMs) {
    if (columns_ == 0) return false;
    const bool fresh = now.state == ValueState::Fresh && std::isfinite(now.value);
    const uint32_t elapsed = started_ ? nowMs - lastMs_ : 0;
    started_ = true;
    lastMs_ = nowMs;
    const bool pause = elapsed > kPauseMs;
    // After a long pause everything is a gap; not more turns than there are columns.
    const uint64_t most = uint64_t(columnUs_) * (columns_ + 1);
    uint64_t into = std::min<uint64_t>(uint64_t(intoUs_) + uint64_t(elapsed) * 1000, most);
    bool moved = false;
    while (into >= columnUs_) {
        push(now_);
        now_ = GraphColumn{};
        if (fresh && !pause) now_.take(now.value);  // a column that no update fell in
        into -= columnUs_;
        moved = true;
    }
    intoUs_ = uint32_t(into);
    if (fresh) now_.take(now.value);
    if (moved) ++moves_;
    return moved;
}

bool GraphLog::range(float& low, float& high) const {
    GraphColumn all;
    for (size_t i = 0; i < columns_; ++i) {
        const GraphColumn& c = memory_[i];
        if (c.empty()) continue;
        all.take(c.low);
        all.take(c.high);
    }
    low = all.low;
    high = all.high;
    return !all.empty();
}

GaugeScale graphScale(float low, float high, float least) {
    double lo = low, hi = high;
    const double most = std::max({double(least), std::fabs(lo) * 1e-4, 1e-6});
    if (hi - lo < most) {
        const double middle = (lo + hi) / 2;
        lo = middle - most / 2;
        hi = middle + most / 2;
    }
    const double room = (hi - lo) * kRoom, step = roundStep((hi - lo) / kParts);
    GaugeScale s{float(std::floor((lo - room) / step + 1e-6) * step), float(std::ceil((hi + room) / step - 1e-6) * step)};
    // Not past 0 for something that does not get there: no RPM below 0.
    if (low >= 0) s.min = std::max(0.0f, s.min);
    if (high <= 0) s.max = std::min(0.0f, s.max);
    if (!(s.max > s.min)) s.max = s.min + float(step);
    return s;
}

GaugeScale keepGraphScale(const GaugeScale& now, float low, float high, float least) {
    const GaugeScale next = graphScale(low, high, least);
    const bool fits = low >= now.min && high <= now.max;
    return fits && next.max - next.min > (now.max - now.min) * 0.5f ? now : next;
}

}  // namespace dash
