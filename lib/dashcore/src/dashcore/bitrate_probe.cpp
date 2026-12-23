#include "bitrate_probe.h"

#include <initializer_list>

#include "ms_time.h"

namespace dash {

BitrateProbe::Verdict BitrateProbe::look(uint32_t nowMs, uint32_t frames, uint32_t errors) {
    if (errors != errors_) {
        if (errors_ == 0) firstErrorMs_ = nowMs;
        framesAtError_ = frames;
    }
    frames_ = frames;
    errors_ = errors;

    if (frames == 0) {
        const bool wrong = errors > kManyErrors || (errors > 0 && msElapsed(nowMs, firstErrorMs_, kErrorsMs));
        return wrong ? Verdict::Wrong : Verdict::Listen;
    }
    const uint32_t clean = frames - framesAtError_;
    if (clean >= kEnoughFrames) return Verdict::Right;
    if (clean >= kFewFrames && msElapsed(nowMs, startMs_, kSlowBusMs)) return Verdict::Right;
    if (frames >= kBadContactFrames && msElapsed(nowMs, startMs_, kBadContactMs)) return Verdict::RightNoisy;
    return Verdict::Listen;
}

size_t bitratesToTry(uint32_t first, uint32_t (&out)[kMostBitrates]) {
    size_t n = 0;
    if (first != 0) out[n++] = first;
    for (uint32_t usual : {500000u, 1000000u, 250000u, 125000u}) {
        if (usual != first) out[n++] = usual;
    }
    return n;
}

}  // namespace dash
