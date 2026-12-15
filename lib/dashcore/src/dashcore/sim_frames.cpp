#include "sim_frames.h"

#include <cmath>
#include <cstring>

#include "encoder.h"
#include "sim_scenario.h"

namespace dash {
namespace sim {

void FrameBuilder::setEcu(const SimEcu* ecu) {
    ecu_ = ecu;
    frames_.assign(ecu ? ecu->messageCount : 0, 0);
}

double FrameBuilder::physicalValue(const SimSignal& s, uint32_t tMs, const double* values) {
    if (s.kind == SignalKind::Channel && values != nullptr && s.channel < Channel::Count) {
        const double v = values[size_t(s.channel)];
        if (std::isfinite(v) && s.scale != 0) return (v - s.convOffset) / s.scale;
    }
    // A slow wave of up to 10 units above the DBC's minimum, as in the mock server; inside
    // the range when that is smaller.
    const double span = s.max > s.min ? std::fmin(10.0, s.max - s.min) : 10.0;
    return s.min + std::fabs(std::sin(tMs / 7000.0 + s.layout.startBit)) * span;
}

bool FrameBuilder::build(size_t index, uint32_t tMs, const double* values, bool flags, CanFrame& out) {
    if (ecu_ == nullptr || index >= ecu_->messageCount) return false;
    const SimMessage& m = ecu_->messages[index];
    out = CanFrame{};
    out.id = m.id;
    out.extended = m.ext;
    out.dlc = m.dlc > 8 ? 8 : m.dlc;
    out.timestampMs = tMs;
    const uint32_t count = frames_[index]++;

    for (uint16_t k = 0; k < m.signalCount; ++k) {
        const SimSignal& s = ecu_->signals[m.firstSignal + k];
        switch (s.kind) {
            case SignalKind::Multiplexor:
                insertBits(out.data, out.dlc, s.layout, 0);  // page 0
                break;
            case SignalKind::Counter:
                insertBits(out.data, out.dlc, s.layout, count);  // insertBits keeps the low bits
                break;
            default:
                if (s.flagBits != 0 && (flags || s.kind != SignalKind::Channel)) {
                    insertBits(out.data, out.dlc, s.layout, flags ? flagPattern(s.flagBits, tMs) : 0);
                } else {
                    encodePhysical(out.data, out.dlc, s.layout, physicalValue(s, tMs, values));
                }
                break;
        }
    }
    return true;
}

const SimSignal* channelSignal(const SimEcu& ecu, Channel c, const SimMessage** message) {
    for (uint16_t i = 0; i < ecu.messageCount; ++i) {
        const SimMessage& m = ecu.messages[i];
        for (uint16_t k = 0; k < m.signalCount; ++k) {
            const SimSignal& s = ecu.signals[m.firstSignal + k];
            if (s.kind == SignalKind::Channel && s.channel == c) {
                if (message != nullptr) *message = &m;
                return &s;
            }
        }
    }
    return nullptr;
}

}  // namespace sim
}  // namespace dash
