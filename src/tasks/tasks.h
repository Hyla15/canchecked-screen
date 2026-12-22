#pragma once

#include <string>

#include "can/can_driver.h"
#include "dashcore/touch_gestures.h"

// FreeRTOS tasks. Priorities: CAN highest, so a slow screen update or serial output can
// never make the firmware miss frames (the RX queue also buffers short stalls).
namespace tasks {

constexpr UBaseType_t kCanPriority = 20;
constexpr UBaseType_t kDisplayPriority = 5;
constexpr UBaseType_t kNetPriority = 4;
constexpr UBaseType_t kTouchPriority = 4;
constexpr UBaseType_t kConsolePriority = 3;
constexpr UBaseType_t kSerialLogPriority = 2;

// Core 1 runs CAN and display; core 0 runs Wi-Fi, the web server and the rest.
constexpr BaseType_t kCanCore = 1;
constexpr BaseType_t kDisplayCore = 1;
constexpr BaseType_t kNetCore = 0;
constexpr BaseType_t kTouchCore = 0;
constexpr BaseType_t kConsoleCore = 0;
constexpr BaseType_t kSerialLogCore = 0;

void startCan();
void startDisplay();
void startSerialLog();
void startConsole();
void startNet();
// After wallclock::begin(), which starts the I2C bus.
void startTouch();

// For the console's "touch": what the touch task has seen since the start.
struct TouchStatus {
    bool found = false;         // the controller answered
    uint32_t gestures = 0;      // actions posted (a held swipe counts each step)
    uint32_t readFailures = 0;  // readings without an answer
    dash::Gesture last = dash::Gesture::None;
    uint32_t lastAgoMs = 0;
};
TouchStatus touchStatus();

// Thread-safe snapshot of the CAN driver counters (zeros before the CAN task started).
CanDriver::Counters canCounters();
CanDriver::ErrorState canErrorState();

// For "stats" and "errors": what the controller reports beyond the counters.
struct CanDiagnostics {
    bool running = false;
    uint16_t tec = 0;  // transmit / receive error counters (error passive from 128)
    uint16_t rec = 0;
    dash::BitTiming timing;  // as the driver set the registers
};
CanDiagnostics canDiagnostics();
// The error codes seen since the CAN start or the last canClearErrorCodes(), most frequent
// first (dash::ErrorCodeCounts::codesText).
std::string canErrorCodesText(const char* indent, size_t maxLines);
void canClearErrorCodes();
// Until the next restart: CAN with 20 quanta, this sample point and SJW (dash::makeBitTiming)
// instead of the driver's timing; 0 for the driver's again. Restarts CAN.
void canSetTiming(uint16_t samplePermille, uint8_t sjw);
// Test hook (console `test canfail <n>`): the next n starts of CAN fail, as when
// the controller does not start; the CAN task tries again (dash::CanRetry). The count goes on
// after a restart for CAN, so the restart limit can be seen; a power cycle clears it.
void canFailStarts(uint32_t n);
// Test hook (console `test displayfail <n>`): after a restart the first n starts of the screen fail;
// the display task tries again (dash::Retry). The restart is up to the caller.
void displayFailStarts(uint32_t n);

}  // namespace tasks
