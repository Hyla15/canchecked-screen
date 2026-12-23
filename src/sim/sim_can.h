#pragma once

#include <esp_twai.h>
#include <esp_twai_onchip.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "dashcore/bus_errors.h"
#include "dashcore/can_frame.h"

namespace sim {

// The simulator's TWAI node (ESP-IDF 5.5 node driver): sends frames without waiting and
// counts what becomes of them. Only the simulator transmits; the dashboard never does.
class SimCan {
public:
    enum class State : uint8_t { Stopped, Active, Warning, Passive, BusOff };

    struct Counters {
        uint32_t sent = 0;       // frames that went out (acknowledged, or in self-test mode)
        uint32_t failed = 0;     // frames that did not: no ACK, or a bus error
        uint32_t queueFull = 0;  // frames not sent because the transmit queue was full
        uint32_t ackErrors = 0;
        uint32_t busErrors = 0;  // every error the controller reported, ACK errors included
        uint32_t busOffs = 0;
        // By dash::BusErrorKind, from the error code capture, since the start or the last
        // clearErrorCodes().
        uint32_t kinds[dash::kBusErrorKinds] = {};
    };

    // `selfTest`: frames need no ACK (the controller's self-test mode), as on a car bus
    // where other nodes acknowledge. Otherwise a frame needs the dashboard's ACK.
    // `resend`: a frame that fails goes out again until it arrives, as an ECU does.
    bool start(int txPin, int rxPin, uint32_t bitrate, bool selfTest, bool resend);
    bool stop();  // false when the node could not be deleted (twai_diag::releaseNode)
    bool running() const { return node_ != nullptr; }

    // Queues one frame without waiting; false when it could not be queued.
    bool send(const dash::CanFrame& f);

    // Call regularly from a task: starts the recovery after a bus-off (and the node again when
    // that does not end, dash::kBusOffRestartMs), and frees transmit slots the driver is done
    // with when it reported nothing back for a while.
    void poll(uint32_t nowMs);

    // Stopped and bus-off as the driver reports them; otherwise from TEC and REC
    // (dash::errorLevel).
    State state() const;
    bool errorCounters(uint16_t& tec, uint16_t& rec) const;
    Counters counters() const;
    // Every bus error's code (type, sending or receiving, where in the frame).
    const dash::ErrorCodeCounts& errorCodes() const { return codes_; }
    void clearErrorCodes() { codes_.reset(); }
    dash::BitTiming bitTiming() const;  // as the driver set the registers (when running)
    uint32_t lastTxMs() const { return lastTxMs_.load(); }  // millis() of the last frame sent

private:
    static bool onTxDone(twai_node_handle_t, const twai_tx_done_event_data_t* e, void* ctx);
    static bool onError(twai_node_handle_t, const twai_error_event_data_t* e, void* ctx);
    static bool onStateChange(twai_node_handle_t, const twai_state_change_event_data_t* e, void* ctx);

    // The driver keeps a pointer to a queued frame and its data until it has gone out, so
    // each frame waits in a slot of its own until "tx done" frees it. No more slots than the
    // driver's queue: on a full queue the driver logs an error for every frame, in the middle
    // of the console's answers. The driver frees a slot just before it takes the next frame
    // from its queue, so with one slot fewer than queue plus controller it always has room.
    static constexpr size_t kQueueDepth = 8;
    static constexpr size_t kSlots = kQueueDepth;
    struct Slot {
        twai_frame_t frame;
        uint8_t data[8];
    };

    Slot slots_[kSlots] = {};
    std::atomic<bool> busy_[kSlots] = {};
    size_t nextSlot_ = 0;
    void freeAllSlots() {
        for (auto& b : busy_) b.store(false);
    }

    twai_node_handle_t node_ = nullptr;
    std::atomic<uint8_t> state_{uint8_t(State::Stopped)};  // as the driver last reported it
    bool busOff() const { return State(state_.load()) == State::BusOff; }
    std::atomic<bool> recovering_{false};
    uint32_t recoverSinceMs_ = 0;
    // What start() was given, to start the node again.
    int txPin_ = -1;
    int rxPin_ = -1;
    uint32_t bitrate_ = 0;
    bool selfTest_ = false;
    bool resend_ = false;
    std::atomic<uint32_t> lastDoneMs_{0};
    std::atomic<uint32_t> lastTxMs_{0};

    std::atomic<uint32_t> sent_{0};
    std::atomic<uint32_t> failed_{0};
    std::atomic<uint32_t> queueFull_{0};
    std::atomic<uint32_t> ackErrors_{0};
    std::atomic<uint32_t> busErrors_{0};
    std::atomic<uint32_t> busOffs_{0};
    dash::ErrorCodeCounts codes_;
};

const char* stateName(SimCan::State s);

}  // namespace sim
