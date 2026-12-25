#include "can_driver.h"

#include <driver/gpio.h>
#include <esp_rom_gpio.h>
#include <esp_timer.h>
#include <soc/gpio_sig_map.h>

#include <cstring>
#include <utility>

#include "app/lock.h"
#include "twai_diag.h"

namespace {

// The transceiver's TX input held recessive (high) by a plain GPIO instead of the controller.
// Listen-only mode alone does not keep the bus free: at a wrong bitrate the ESP32-S3's
// controller still drove dominant bits in it (with REC held at 128 by the driver's errata
// workaround), some 200 bit errors a second for the simulator on the bench. And a deleted node
// leaves the pin connected to the controller's output.
void holdRecessive(int pin) {
    if (pin < 0) return;
    gpio_set_level(gpio_num_t(pin), 1);
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << pin;
    io.mode = GPIO_MODE_OUTPUT;
    gpio_config(&io);
    gpio_set_level(gpio_num_t(pin), 1);
}

}  // namespace

CanDriver::CanDriver(size_t queueLength) {
    queue_ = xQueueCreate(queueLength, sizeof(dash::CanFrame));
    nodeMutex_ = xSemaphoreCreateMutex();
    configASSERT(queue_ && nodeMutex_);
}

CanDriver::~CanDriver() {
    stop();
    if (queue_) vQueueDelete(queue_);
    if (nodeMutex_) vSemaphoreDelete(nodeMutex_);
}

bool CanDriver::start(int txPin, int rxPin, uint32_t bitrate, bool listenOnly, const dash::BitTiming* timing) {
    // CAN did not start: no node, and a pin that cannot disturb the bus.
    const auto failed = [&](esp_err_t err) {
        lastError_ = err;
        holdRecessive(txPin);
        return false;
    };
    if (!stop()) return failed(ESP_ERR_INVALID_STATE);  // the old node still holds the controller
    txPin_ = txPin;
    rxPin_ = rxPin;

    // Listening, the controller gets no TX pin at all: nothing it does can reach the bus.
    listenOnly_ = listenOnly;
    cut_.store(false);
    if (listenOnly) holdRecessive(txPin);
    else gpio_set_level(gpio_num_t(txPin), 1);  // what the pin has when onError() takes it from the controller
    twai_onchip_node_config_t cfg = {};
    cfg.io_cfg.tx = listenOnly ? GPIO_NUM_NC : gpio_num_t(txPin);
    cfg.io_cfg.rx = gpio_num_t(rxPin);
    cfg.io_cfg.quanta_clk_out = GPIO_NUM_NC;
    cfg.io_cfg.bus_off_indicator = GPIO_NUM_NC;
    cfg.bit_timing.bitrate = bitrate;
    cfg.tx_queue_depth = 1;  // never used: the firmware does not transmit
    cfg.fail_retry_cnt = 0;
    cfg.flags.enable_listen_only = listenOnly ? 1 : 0;

    twai_node_handle_t node = nullptr;
    esp_err_t err = twai_new_node_onchip(&cfg, &node);
    if (err != ESP_OK) {
        log_e("twai_new_node_onchip failed: %s", esp_err_to_name(err));
        return failed(err);
    }

    err = twai_diag::setBitTiming(node, bitrate, timing);
    if (err != ESP_OK) {
        twai_diag::releaseNode(node);
        return failed(err);
    }

    twai_event_callbacks_t cbs = {};
    cbs.on_rx_done = &CanDriver::onRxDone;
    cbs.on_error = &CanDriver::onError;
    cbs.on_state_change = &CanDriver::onStateChange;
    err = twai_node_register_event_callbacks(node, &cbs, this);
    if (err == ESP_OK) err = twai_node_enable(node);
    if (err != ESP_OK) {
        log_e("TWAI start failed: %s", esp_err_to_name(err));
        twai_diag::releaseNode(node);  // enable may have started the controller before it failed
        return failed(err);
    }

    xQueueReset(queue_);
    errorState_.store(uint8_t(ErrorState::Active));
    lastError_ = ESP_OK;
    node_ = node;
    bitrate_ = bitrate;
    return true;
}

bool CanDriver::stop() {
    twai_node_handle_t node = nullptr;
    {
        app::Lock l(nodeMutex_);  // the console can be reading its counters
        node = std::exchange(node_, nullptr);
    }
    const bool released = twai_diag::releaseNode(node);
    if (node != nullptr) holdRecessive(txPin_);
    return released;
}

bool CanDriver::receive(dash::CanFrame& out, TickType_t timeout) {
    if (node_ != nullptr) twai_diag::allowErrors();
    return xQueueReceive(queue_, &out, timeout) == pdTRUE;
}

CanDriver::Counters CanDriver::counters() const {
    Counters c;
    c.rxFrames = rxFrames_.load();
    c.rxQueueDrops = rxQueueDrops_.load();
    c.busErrors = busErrors_.load();
    c.overruns = twai_diag::bufferOverruns();
    codes_.kinds(c.kinds);
    return c;
}

void CanDriver::resetCounters() {
    rxFrames_ = 0;
    rxQueueDrops_ = 0;
    busErrors_ = 0;
    codes_.reset();
}

bool CanDriver::errorCounters(uint16_t& tec, uint16_t& rec) const {
    app::Lock l(nodeMutex_);
    if (node_ == nullptr) return false;
    twai_node_status_t st = {};
    if (twai_node_get_info(node_, &st, nullptr) != ESP_OK) return false;
    tec = st.tx_error_count;
    rec = st.rx_error_count;
    return true;
}

CanDriver::ErrorState CanDriver::errorState() const {
    const auto s = ErrorState(errorState_.load());
    uint16_t tec = 0, rec = 0;
    if (s == ErrorState::BusOff || !errorCounters(tec, rec)) return s;
    switch (dash::errorLevel(tec, rec)) {
        case dash::ErrorLevel::Passive: return ErrorState::Passive;
        case dash::ErrorLevel::Warning: return ErrorState::Warning;
        default: return ErrorState::Active;
    }
}

bool CanDriver::lineLow() const { return rxPin_ >= 0 && gpio_get_level(gpio_num_t(rxPin_)) == 0; }

bool CanDriver::recover() {
    if (node_ == nullptr) return false;
    return twai_node_recover(node_) == ESP_OK;
}

// --- ISR callbacks (TWAI ISR is not in IRAM in this build, so neither are these) ----

bool CanDriver::onRxDone(twai_node_handle_t handle, const twai_rx_done_event_data_t*, void* ctx) {
    auto* self = static_cast<CanDriver*>(ctx);
    uint8_t buf[TWAI_FRAME_MAX_LEN] = {};
    twai_frame_t rx = {};
    rx.buffer = buf;
    rx.buffer_len = sizeof buf;
    if (twai_node_receive_from_isr(handle, &rx) != ESP_OK) return false;

    dash::CanFrame f;
    f.id = rx.header.id;
    f.extended = rx.header.ide;
    f.rtr = rx.header.rtr;
    f.dlc = rx.header.dlc > 8 ? 8 : uint8_t(rx.header.dlc);
    std::memcpy(f.data, buf, sizeof f.data);
    f.timestampMs = uint32_t(esp_timer_get_time() / 1000);

    self->rxFrames_.fetch_add(1, std::memory_order_relaxed);
    if (!self->listenOnly_) {
        self->harm_.frame();
        self->harmNow_.store(self->harm_.count(), std::memory_order_relaxed);
    }
    BaseType_t woken = pdFALSE;
    if (xQueueSendFromISR(self->queue_, &f, &woken) != pdTRUE) {
        self->rxQueueDrops_.fetch_add(1, std::memory_order_relaxed);
    }
    return woken == pdTRUE;
}

bool CanDriver::onError(twai_node_handle_t, const twai_error_event_data_t*, void* ctx) {
    auto* self = static_cast<CanDriver*>(ctx);
    // Once its pin is off the controller, it does not see its own acknowledge on the bus: these are no errors of the bus.
    if (self->cut_.load(std::memory_order_relaxed)) return false;
    self->busErrors_.fetch_add(1, std::memory_order_relaxed);
    // The driver's flags leave out CRC errors and where the error was: the register has both.
    self->codes_.add(twai_diag::lastErrorCode());
    if (!self->listenOnly_) {
        const bool stop = self->harm_.error();
        self->harmNow_.store(self->harm_.count(), std::memory_order_relaxed);
        if (stop) {
            // The pin becomes a plain output again, which is high: recessive. The controller goes on, but nobody hears it.
            esp_rom_gpio_connect_out_signal(uint32_t(self->txPin_), SIG_GPIO_OUT_IDX, false, false);
            self->cut_.store(true);
        }
    }
    return false;
}

bool CanDriver::onStateChange(twai_node_handle_t, const twai_state_change_event_data_t* e, void* ctx) {
    auto* self = static_cast<CanDriver*>(ctx);
    uint8_t s = uint8_t(ErrorState::Active);
    switch (e->new_sta) {
        case TWAI_ERROR_ACTIVE: s = uint8_t(ErrorState::Active); break;
        case TWAI_ERROR_WARNING: s = uint8_t(ErrorState::Warning); break;
        case TWAI_ERROR_PASSIVE: s = uint8_t(ErrorState::Passive); break;
        case TWAI_ERROR_BUS_OFF: s = uint8_t(ErrorState::BusOff); break;
    }
    self->errorState_.store(s, std::memory_order_relaxed);
    return false;
}
