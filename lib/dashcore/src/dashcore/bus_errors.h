#pragma once

// CAN bus errors as the TWAI controller reports them, for the dashboard and the simulator.
//
// The ESP-IDF 5.5 node driver only says bit, form, stuff or ACK, and nothing for a CRC error.
// The controller itself captures more for every bus error, in its error code capture (ECC)
// register (SJA1000 layout): the type of the error, whether the node was sending or
// receiving, and where in the frame it happened. These functions read that byte; the firmware
// reads the register (lib/twai_diag).

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>

namespace dash {

enum class BusErrorKind : uint8_t { Bit, Stuff, Form, Crc, Ack, Other };
constexpr size_t kBusErrorKinds = 6;

const char* busErrorKindName(BusErrorKind k);  // "bit", "stuff", "form", "CRC", "ACK", "other"

// Errors per kind, indexed by BusErrorKind, as text: "bit 0, stuff 58, form 0, CRC 600, ACK 6, other 0".
std::string busErrorKindsText(const uint32_t (&kinds)[kBusErrorKinds]);

// The parts of an ECC byte: bits 7-6 the type (bit, form, stuff, other), bit 5 the direction
// (1 = while receiving), bits 4-0 the segment of the frame.
inline uint8_t errorCodeSegment(uint8_t ecc) { return ecc & 0x1F; }
inline bool errorCodeWhileReceiving(uint8_t ecc) { return (ecc & 0x20) != 0; }

// No code: the register had nothing captured when it was read (segment 0 does not exist).
constexpr uint8_t kNoErrorCode = 0x00;

// The kind of error: bit, form and stuff by their type; an "other" error in the CRC or just
// after it is a CRC error, in the ACK slot an ACK error. kNoErrorCode is "other".
BusErrorKind busErrorKind(uint8_t ecc);

// Where in the frame: "data field", "CRC delimiter", "ACK slot", ...; "segment 0x.." when the
// code is not one the controller uses.
const char* errorSegmentName(uint8_t segment);

// One line about a code: "0xF8 CRC while receiving, in the CRC delimiter".
// kNoErrorCode: "0x00 no code captured".
std::string describeErrorCode(uint8_t ecc);

// How often each code was seen. add() may be called from an interrupt.
class ErrorCodeCounts {
public:
    ErrorCodeCounts() { reset(); }

    void add(uint8_t ecc) { counts_[ecc].fetch_add(1, std::memory_order_relaxed); }
    void reset();

    uint32_t at(uint8_t ecc) const { return counts_[ecc].load(std::memory_order_relaxed); }
    uint32_t total() const;
    uint32_t ofKind(BusErrorKind k) const;

    void kinds(uint32_t (&out)[kBusErrorKinds]) const;
    std::string kindsText() const;  // busErrorKindsText of kinds()

    // The codes seen, most frequent first, one per line with `indent` before it; at most
    // `maxLines` (the rest is summed up in one last line). Empty when there were none.
    std::string codesText(const char* indent, size_t maxLines) const;

private:
    std::atomic<uint32_t> counts_[256];
};

// How many bus errors may interrupt the program. At a wrong bitrate, or with noise on the wires, the controller has up to
// 40 of them every millisecond. Seen on the bench at 1 Mbit/s: the processor then sometimes got to nothing else for
// 300 ms, and the interrupt watchdog restarted the dashboard. So the interrupt goes off after kMost of them, until the
// task has had its turn: up to 5000 a second are counted, far more than any rule here needs. Until refill() is called for
// the first time there is no limit. Not thread-safe: the owner keeps the interrupt and the task apart.
class ErrorBudget {
public:
    static constexpr uint32_t kMost = 25;
    static constexpr uint32_t kForMs = 5;

    // In the interrupt, for each error. False: that was the last one for now, switch the interrupt off.
    bool spend() {
        if (left_ > 0) --left_;
        return left_ > 0 || !limited_;
    }
    // In the task, as often as it likes. True: switch the interrupt on again.
    bool refill(uint32_t nowMs);

private:
    bool limited_ = false;
    uint32_t left_ = 0;
    uint32_t filledMs_ = 0;
};

// Frames and errors in the last minute, from two running totals sampled about once a second
// (from snapshots, so up to a second old). Not thread-safe: its owner samples and reads it.
class MinuteRate {
public:
    struct Window {
        uint32_t ms = 0;  // how long the window is: up to 60 s, less just after a reset
        uint32_t frames = 0;
        uint32_t errors = 0;
        // Errors per frame attempt (frames + errors), in percent; 0 without either.
        double percent() const;
    };

    void reset(uint32_t nowMs, uint32_t frames, uint32_t errors);
    // Call often (every 100 ms is fine); keeps one snapshot per second.
    void sample(uint32_t nowMs, uint32_t frames, uint32_t errors);
    Window window() const;

    static constexpr uint32_t kWindowMs = 60000;

private:
    struct Snapshot {
        uint32_t ms;
        uint32_t frames;
        uint32_t errors;
    };
    static constexpr size_t kSnapshots = 64;  // more than 60 one-second steps
    Snapshot snaps_[kSnapshots] = {};
    size_t count_ = 0;
    size_t newest_ = 0;
};

// The bit timing of a TWAI controller, as its BTR registers hold it.
struct BitTiming {
    uint32_t clockHz = 0;  // the controller's clock (APB, 80 MHz)
    uint32_t brp = 0;      // prescaler: one time quantum is brp clock cycles
    uint8_t tseg1 = 0;     // quanta before the sample point (after the sync quantum)
    uint8_t tseg2 = 0;     // quanta after it
    uint8_t sjw = 0;       // synchronisation jump width in quanta
    bool tripleSampling = false;

    uint32_t quanta() const { return 1u + tseg1 + tseg2; }
    uint32_t bitrate() const;
    uint16_t samplePointPermille() const;
    // "250 kbit/s: 80 MHz / 16 = 20 quanta, sample point 80.0 %, SJW 4".
    std::string text() const;
};

// A bit timing of 20 quanta for `bitrate`, with the sample point at or before `samplePermille`
// (at least one quantum after it) and the SJW asked for, at most the quanta after the sample
// point and 4. False when the clock cannot be divided into 20 quanta at that bitrate.
bool makeBitTiming(uint32_t clockHz, uint32_t bitrate, uint16_t samplePermille, uint8_t sjw, BitTiming& out);

// The bit timing of the dashboard and the simulator: sample point 80 %, SJW 3, as the
// TWAI_TIMING_CONFIG_* macros of the older ESP-IDF driver. The node driver of ESP-IDF 5.5
// picks SJW 1 at 125 and 250 kbit/s itself; at 250 kbit/s that lost 0.3 % of the frames on
// the bench (docs/simulator.md, "Bus errors").
constexpr uint16_t kSamplePointPermille = 800;
constexpr uint8_t kSyncJumpWidth = 3;
inline bool standardBitTiming(uint32_t clockHz, uint32_t bitrate, BitTiming& out) {
    return makeBitTiming(clockHz, bitrate, kSamplePointPermille, kSyncJumpWidth, out);
}

// The error level from the error counters, as the controller sets it: error passive when
// either counter is 128 or more, the warning level from 96 (the TWAI default limit). Both
// boards take warning and passive from the counters, not from the driver's state callback:
// the ESP-IDF 5.5 node driver reports no change from warning back to active (the HAL's
// "below the warning limit" event is not one of the states it passes on).
enum class ErrorLevel : uint8_t { Active, Warning, Passive };
constexpr uint16_t kErrorWarningLimit = 96;
constexpr uint16_t kErrorPassiveLimit = 128;
constexpr ErrorLevel errorLevel(uint16_t tec, uint16_t rec) {
    return (tec >= kErrorPassiveLimit || rec >= kErrorPassiveLimit)   ? ErrorLevel::Passive
           : (tec >= kErrorWarningLimit || rec >= kErrorWarningLimit) ? ErrorLevel::Warning
                                                                      : ErrorLevel::Active;
}

// After a bus-off the controller needs 128 times 11 recessive bits, at most 11 ms (125 kbit/s).
// When the driver still says bus-off this long after the recovery started, the node is started
// again: on the bench a classic ESP32 stayed in bus-off after the dashboard's boot text.
constexpr uint32_t kBusOffRestartMs = 1000;

}  // namespace dash
