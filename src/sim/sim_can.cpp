#include "sim_can.h"

#include <Arduino.h>
#include <esp_timer.h>

#include <cstring>

#include "dashcore/ms_time.h"
#include "twai_diag.h"

namespace sim {
namespace {

inline uint32_t nowMsIsr() { return uint32_t(esp_timer_get_time() / 1000); }

// Slots the driver has not given back after this long, with its queue empty, are free:
// a frame takes about 1 ms even at 125 kbit/s.
constexpr uint32_t kSlotTimeoutMs = 500;

}  // namespace

const char* stateName(SimCan::State s) {
    switch (s) {
        case SimCan::State::Stopped: return "stopped";
        case SimCan::State::Active: return "active";
        case SimCan::State::Warning: return "warning";
        case SimCan::State::Passive: return "passive";
        case SimCan::State::BusOff: return "bus-off";
    }
    return "?";
}

bool SimCan::start(int txPin, int rxPin, uint32_t bitrate, bool selfTest, bool resend) {
    if (!stop()) {
        log_e("the previous TWAI node still holds the controller");
        return false;
    }

    twai_onchip_node_config_t cfg = {};
    cfg.io_cfg.tx = gpio_num_t(txPin);
    cfg.io_cfg.rx = gpio_num_t(rxPin);
    cfg.io_cfg.quanta_clk_out = GPIO_NUM_NC;
    cfg.io_cfg.bus_off_indicator = GPIO_NUM_NC;
    cfg.bit_timing.bitrate = bitrate;
    cfg.tx_queue_depth = kQueueDepth;
    cfg.fail_retry_cnt = resend ? -1 : 0;  // 0: one attempt per frame, one without ACK counts as failed; -1: for ever
    cfg.flags.enable_self_test = selfTest ? 1 : 0;
    cfg.flags.no_receive_rtr = 1;

    twai_node_handle_t node = nullptr;
    esp_err_t err = twai_new_node_onchip(&cfg, &node);
    if (err != ESP_OK) {
        log_e("twai_new_node_onchip failed: %s", esp_err_to_name(err));
        return false;
    }
    err = twai_diag::setBitTiming(node, bitrate);  // the dashboard's timing (dash::standardBitTiming)
    if (err != ESP_OK) {
        twai_diag::releaseNode(node);
        return false;
    }
    twai_event_callbacks_t cbs = {};
    cbs.on_tx_done = &SimCan::onTxDone;
    cbs.on_error = &SimCan::onError;
    cbs.on_state_change = &SimCan::onStateChange;
    err = twai_node_register_event_callbacks(node, &cbs, this);
    freeAllSlots();
    nextSlot_ = 0;
    if (err == ESP_OK) err = twai_node_enable(node);
    if (err != ESP_OK) {
        log_e("TWAI start failed: %s", esp_err_to_name(err));
        twai_diag::releaseNode(node);  // enable may have started the controller before it failed
        return false;
    }
    state_.store(uint8_t(State::Active));
    recovering_.store(false);
    lastDoneMs_.store(millis());
    node_ = node;
    txPin_ = txPin;
    rxPin_ = rxPin;
    bitrate_ = bitrate;
    selfTest_ = selfTest;
    resend_ = resend;
    return true;
}

bool SimCan::stop() {
    twai_node_handle_t node = node_;
    node_ = nullptr;
    const bool released = twai_diag::releaseNode(node);
    if (node != nullptr) {
        freeAllSlots();
        state_.store(uint8_t(State::Stopped));
    }
    return released;
}

bool SimCan::send(const dash::CanFrame& f) {
    if (node_ == nullptr || busOff()) return false;
    size_t slot = kSlots;
    for (size_t k = 0; k < kSlots; ++k) {
        const size_t i = (nextSlot_ + k) % kSlots;
        if (!busy_[i].load()) {
            slot = i;
            break;
        }
    }
    if (slot == kSlots) {
        queueFull_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    Slot& s = slots_[slot];
    std::memcpy(s.data, f.data, sizeof s.data);
    s.frame = twai_frame_t{};
    s.frame.header.id = f.id;
    s.frame.header.ide = f.extended ? 1 : 0;
    s.frame.header.dlc = f.dlc > 8 ? 8 : f.dlc;
    s.frame.buffer = s.data;
    s.frame.buffer_len = s.frame.header.dlc;
    busy_[slot].store(true);
    const esp_err_t err = twai_node_transmit(node_, &s.frame, 0);
    if (err != ESP_OK) {
        busy_[slot].store(false);
        // Bus-off (ESP_ERR_INVALID_STATE, just after the check above) is no full queue.
        if (err != ESP_ERR_INVALID_STATE) queueFull_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    nextSlot_ = (slot + 1) % kSlots;
    return true;
}

void SimCan::poll(uint32_t nowMs) {
    if (node_ == nullptr) return;
    if (busOff()) {
        if (!recovering_.load()) {
            // Recovery waits for 128 times 11 recessive bits, then the node is active again.
            if (twai_node_recover(node_) == ESP_OK) {
                recovering_.store(true);
                recoverSinceMs_ = nowMs;
            }
        } else if (dash::msElapsed(nowMs, recoverSinceMs_, dash::kBusOffRestartMs)) {
            log_w("still bus-off %lu ms after the recovery started: starting the node again",
                  (unsigned long)dash::kBusOffRestartMs);
            start(txPin_, rxPin_, bitrate_, selfTest_, resend_);
            return;
        }
    }
    // Frames the driver dropped (around a bus-off) never come back with "tx done": free
    // their slots once its queue is empty and nothing came back for a while.
    if (dash::msElapsed(nowMs, lastDoneMs_.load(), kSlotTimeoutMs)) {
        twai_node_status_t st = {};
        if (twai_node_get_info(node_, &st, nullptr) == ESP_OK && st.tx_queue_remaining == kQueueDepth) {
            freeAllSlots();
            lastDoneMs_.store(nowMs);
        }
    }
}

SimCan::State SimCan::state() const {
    const State s = State(state_.load());
    uint16_t tec = 0, rec = 0;
    if (s == State::Stopped || s == State::BusOff || !errorCounters(tec, rec)) return s;
    switch (dash::errorLevel(tec, rec)) {
        case dash::ErrorLevel::Passive: return State::Passive;
        case dash::ErrorLevel::Warning: return State::Warning;
        default: return State::Active;
    }
}

bool SimCan::errorCounters(uint16_t& tec, uint16_t& rec) const {
    if (node_ == nullptr) return false;
    twai_node_status_t st = {};
    if (twai_node_get_info(node_, &st, nullptr) != ESP_OK) return false;
    tec = st.tx_error_count;
    rec = st.rx_error_count;
    return true;
}

SimCan::Counters SimCan::counters() const {
    Counters c;
    c.sent = sent_.load();
    c.failed = failed_.load();
    c.queueFull = queueFull_.load();
    c.ackErrors = ackErrors_.load();
    c.busErrors = busErrors_.load();
    c.busOffs = busOffs_.load();
    codes_.kinds(c.kinds);
    return c;
}

dash::BitTiming SimCan::bitTiming() const {
    return node_ != nullptr ? twai_diag::bitTiming() : dash::BitTiming{};
}

// --- ISR callbacks ------------------------------------------------------------------------

bool SimCan::onTxDone(twai_node_handle_t, const twai_tx_done_event_data_t* e, void* ctx) {
    auto* self = static_cast<SimCan*>(ctx);
    const uint32_t now = nowMsIsr();
    for (size_t i = 0; i < kSlots; ++i) {
        if (e->done_tx_frame == &self->slots_[i].frame) {
            self->busy_[i].store(false);
            break;
        }
    }
    self->lastDoneMs_.store(now);
    if (e->is_tx_success) {
        self->sent_.fetch_add(1, std::memory_order_relaxed);
        self->lastTxMs_.store(now);
    } else {
        self->failed_.fetch_add(1, std::memory_order_relaxed);
    }
    return false;
}

bool SimCan::onError(twai_node_handle_t, const twai_error_event_data_t*, void* ctx) {
    auto* self = static_cast<SimCan*>(ctx);
    const uint8_t code = twai_diag::lastErrorCode();
    self->codes_.add(code);
    self->busErrors_.fetch_add(1, std::memory_order_relaxed);
    if (dash::busErrorKind(code) == dash::BusErrorKind::Ack) self->ackErrors_.fetch_add(1, std::memory_order_relaxed);
    return false;
}

bool SimCan::onStateChange(twai_node_handle_t, const twai_state_change_event_data_t* e, void* ctx) {
    auto* self = static_cast<SimCan*>(ctx);
    State s = State::Active;
    switch (e->new_sta) {
        case TWAI_ERROR_ACTIVE: s = State::Active; break;
        case TWAI_ERROR_WARNING: s = State::Warning; break;
        case TWAI_ERROR_PASSIVE: s = State::Passive; break;
        case TWAI_ERROR_BUS_OFF: s = State::BusOff; break;
    }
    if (s == State::BusOff) self->busOffs_.fetch_add(1, std::memory_order_relaxed);
    else self->recovering_.store(false);
    self->state_.store(uint8_t(s));
    return false;
}

}  // namespace sim
