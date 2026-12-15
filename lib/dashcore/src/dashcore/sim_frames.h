#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "can_frame.h"
#include "channels.h"
#include "sim_ecu.h"

// Builds the bench simulator's frames: each signal of a message gets the value of the
// channel it carries, a counter, or a slow wave (docs/simulator.md, "Frames from the DBC").
namespace dash {
namespace sim {

class FrameBuilder {
public:
    // Starts on `ecu` (kept by pointer: the generated tables are static); counters restart.
    void setEcu(const SimEcu* ecu);
    const SimEcu* ecu() const { return ecu_; }

    // The frame of message `index` at `tMs` (time since the scenario started) with the
    // channel values `values` (dashboard units; NaN: none, the signal gets a wave). With
    // `flags`, bit-mask signals get flagPattern() of the bits their DBC names; otherwise 0
    // unless they carry a channel. Counters go up by one per frame of their message.
    bool build(size_t index, uint32_t tMs, const double* values, bool flags, CanFrame& out);

    // The physical value (DBC units) a channel or wave signal gets at `tMs`: the channel's
    // value converted to the DBC's unit, or the wave when there is none.
    static double physicalValue(const SimSignal& s, uint32_t tMs, const double* values);

private:
    const SimEcu* ecu_ = nullptr;
    std::vector<uint32_t> frames_;  // frames built per message, for counters
};

// The signal of `ecu` that carries channel `c`, and its message; nullptr when none does.
const SimSignal* channelSignal(const SimEcu& ecu, Channel c, const SimMessage** message = nullptr);

}  // namespace sim
}  // namespace dash
