#pragma once

#include <Arduino.h>
#include <esp_twai.h>
#include <esp_twai_onchip.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include <atomic>

#include "dashcore/can_frame.h"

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
        uint32_t busErrors = 0;     // all error events
        uint32_t bitErrors = 0;
        uint32_t stuffErrors = 0;
        uint32_t formErrors = 0;
        uint32_t ackErrors = 0;
    };

    enum class ErrorState : uint8_t { Active, Warning, Passive, BusOff };

    explicit CanDriver(size_t queueLength = 256);
    ~CanDriver();

    bool start(int txPin, int rxPin, uint32_t bitrate, bool listenOnly);
    void stop();

    bool running() const { return node_ != nullptr; }
    uint32_t bitrate() const { return bitrate_; }
    bool listenOnly() const { return listenOnly_; }

    // Waits up to `timeout` for a frame. Returns false on timeout.
    bool receive(dash::CanFrame& out, TickType_t timeout);

    Counters counters() const;
    void resetCounters();
    ErrorState errorState() const { return ErrorState(errorState_.load()); }

    // Starts bus-off recovery (only meaningful in normal mode).
    bool recover();

private:
    static bool onRxDone(twai_node_handle_t, const twai_rx_done_event_data_t*, void* ctx);
    static bool onError(twai_node_handle_t, const twai_error_event_data_t* e, void* ctx);
    static bool onStateChange(twai_node_handle_t, const twai_state_change_event_data_t* e,
                              void* ctx);

    QueueHandle_t queue_ = nullptr;
    twai_node_handle_t node_ = nullptr;
    uint32_t bitrate_ = 0;
    bool listenOnly_ = false;

    std::atomic<uint32_t> rxFrames_{0};
    std::atomic<uint32_t> rxQueueDrops_{0};
    std::atomic<uint32_t> busErrors_{0};
    std::atomic<uint32_t> bitErrors_{0};
    std::atomic<uint32_t> stuffErrors_{0};
    std::atomic<uint32_t> formErrors_{0};
    std::atomic<uint32_t> ackErrors_{0};
    std::atomic<uint8_t> errorState_{uint8_t(ErrorState::Active)};
};
