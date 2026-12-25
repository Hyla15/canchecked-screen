#pragma once

#include <Arduino.h>
#include <esp_twai.h>
#include <esp_twai_onchip.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

#include <atomic>

#include "dashcore/bus_errors.h"
#include "dashcore/can_frame.h"
#include "dashcore/harm_limit.h"

// Receive-only wrapper around the ESP-IDF 5.5 TWAI node driver.
//
// The firmware never transmits application frames. In normal mode the controller still
// acknowledges frames in hardware, which is required when the dashboard and the ECU are
// the only two nodes on the bus. Listen-only mode neither ACKs nor sends error frames.
//
// Frames are read in the RX interrupt callback and pushed into a FreeRTOS queue that the
// CAN task drains, so a slow consumer never stalls the controller.
class CanDriver {
public:
    struct Counters {
        uint32_t rxFrames = 0;
        uint32_t rxQueueDrops = 0;  // frames lost because the queue was full
        uint32_t overruns = 0;      // twai_diag::bufferOverruns(), since the start of the dashboard
        uint32_t busErrors = 0;     // all bus errors since the start
        // By dash::BusErrorKind, from the controller's error code capture, since the start or
        // the last clearErrorCodes().
        uint32_t kinds[dash::kBusErrorKinds] = {};
    };

    enum class ErrorState : uint8_t { Active, Warning, Passive, BusOff };

    explicit CanDriver(size_t queueLength = 256);
    ~CanDriver();

    // With dash::standardBitTiming(), or `timing` instead (the console's `timing` command).
    // False: the controller did not start, see lastError().
    bool start(int txPin, int rxPin, uint32_t bitrate, bool listenOnly, const dash::BitTiming* timing = nullptr);
    // False when the node could not be deleted: it is deleted again by the next start().
    bool stop();
    // Why the last start() failed.
    esp_err_t lastError() const { return lastError_; }

    bool running() const { return node_ != nullptr; }
    uint32_t bitrate() const { return bitrate_; }
    bool listenOnly() const { return listenOnly_; }
    // It stopped acknowledging, and answering with error frames, by itself: that could have put the ECU off the bus
    // (dash::HarmLimit). Until the next start(), which has to be a listening one.
    bool stoppedItself() const { return cut_.load(); }
    // HarmLimit::count().
    uint32_t harm() const { return harmNow_.load(); }

    // Waits up to `timeout` for a frame. Returns false on timeout. Call it all the time: it also makes room for the next
    // bus errors (twai_diag::allowErrors).
    bool receive(dash::CanFrame& out, TickType_t timeout);

    Counters counters() const;
    void resetCounters();

    // Every bus error's code (type, direction, where in the frame): see dashcore/bus_errors.h.
    const dash::ErrorCodeCounts& errorCodes() const { return codes_; }
    void clearErrorCodes() { codes_.reset(); }

    // The controller's transmit and receive error counters; false when not running.
    bool errorCounters(uint16_t& tec, uint16_t& rec) const;
    // Bus-off as the driver reports it; otherwise from TEC and REC (dash::errorLevel).
    ErrorState errorState() const;

    // The bus's line as the transceiver gives it at this moment: low is dominant.
    bool lineLow() const;

    // Starts bus-off recovery (only meaningful in normal mode).
    bool recover();

private:
    static bool onRxDone(twai_node_handle_t, const twai_rx_done_event_data_t*, void* ctx);
    static bool onError(twai_node_handle_t, const twai_error_event_data_t* e, void* ctx);
    static bool onStateChange(twai_node_handle_t, const twai_state_change_event_data_t* e,
                              void* ctx);

    QueueHandle_t queue_ = nullptr;
    twai_node_handle_t node_ = nullptr;      // changed by the CAN task only
    SemaphoreHandle_t nodeMutex_ = nullptr;  // for another task that uses it, while the CAN task deletes it
    int txPin_ = -1;
    int rxPin_ = -1;
    esp_err_t lastError_ = ESP_OK;
    uint32_t bitrate_ = 0;
    bool listenOnly_ = false;
    dash::HarmLimit harm_;             // only in the interrupt; goes on over a stop
    std::atomic<uint32_t> harmNow_{0};
    std::atomic<bool> cut_{false};

    std::atomic<uint32_t> rxFrames_{0};
    std::atomic<uint32_t> rxQueueDrops_{0};
    std::atomic<uint32_t> busErrors_{0};
    dash::ErrorCodeCounts codes_;
    std::atomic<uint8_t> errorState_{uint8_t(ErrorState::Active)};
};
