#pragma once

#include <cstddef>
#include <cstdint>

// Finding the bitrate of a bus by listening at one bitrate after the other. This judges what is heard at
// one; the controller itself is in src/can/bitrate_detect.
//
// A frame has a checksum of 15 bits and a fixed form, so at a wrong bitrate none comes in whole: a few good
// frames prove the bitrate, also with errors beside them. Those are there at the right one too: with only
// the ECU and the dashboard on the bus nobody acknowledges while the dashboard listens, and the ECU's first
// 16 frames or so end in error frames, until it is error passive (docs/hardware.md, "CAN behaviour").
namespace dash {

class BitrateProbe {
public:
    static constexpr uint32_t kEnoughFrames = 5;      // without an error in between
    static constexpr uint32_t kFewFrames = 2;         // on a bus with little on it, after kSlowBusMs
    static constexpr uint32_t kSlowBusMs = 400;
    static constexpr uint32_t kManyErrors = 20;       // and not one good frame: a wrong bitrate, on a busy bus
    static constexpr uint32_t kErrorsMs = 60;         // and on a bus with little on it, so long after the first error
    static constexpr uint32_t kBadContactMs = 600;    // good frames, but always errors between them
    static constexpr uint32_t kBadContactFrames = 10;

    enum class Verdict : uint8_t {
        Listen,      // not known yet
        Right,       // clean frames: this is the bitrate, and acknowledging them does no harm
        RightNoisy,  // this is the bitrate, but frames keep going wrong
        Wrong,
    };

    explicit BitrateProbe(uint32_t nowMs) : startMs_(nowMs) {}

    // `frames` and `errors`: how many since the start of the probe.
    Verdict look(uint32_t nowMs, uint32_t frames, uint32_t errors);

    // Nothing at all came in: the bus is silent, so another bitrate would not say more.
    bool silent() const { return frames_ == 0 && errors_ == 0; }

private:
    uint32_t startMs_;
    uint32_t frames_ = 0;
    uint32_t errors_ = 0;
    uint32_t framesAtError_ = 0;  // how many there were at the last error
    uint32_t firstErrorMs_ = 0;
};

// The bitrates to try, in order: first the one that is most likely (of the profile, or found before), then the
// usual ones. Writes them to `out` and returns how many: at most kMostBitrates.
constexpr size_t kMostBitrates = 5;
size_t bitratesToTry(uint32_t first, uint32_t (&out)[kMostBitrates]);

}  // namespace dash
