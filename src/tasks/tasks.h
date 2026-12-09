#pragma once

#include "can/can_driver.h"

// FreeRTOS tasks. Priorities: CAN highest, so a slow screen update or serial output can
// never make the firmware miss frames (the RX queue also buffers short stalls).
namespace tasks {

constexpr UBaseType_t kCanPriority = 20;
constexpr UBaseType_t kDisplayPriority = 5;
constexpr UBaseType_t kConsolePriority = 3;
constexpr UBaseType_t kSerialLogPriority = 2;

// Core 1 runs CAN and display; core 0 is left for WiFi and the web server (phase 3).
constexpr BaseType_t kCanCore = 1;
constexpr BaseType_t kDisplayCore = 1;
constexpr BaseType_t kConsoleCore = 0;
constexpr BaseType_t kSerialLogCore = 0;

void startCan();
void startDisplay();
void startSerialLog();
void startConsole();

// Thread-safe snapshot of the CAN driver counters (zeros before the CAN task started).
CanDriver::Counters canCounters();
CanDriver::ErrorState canErrorState();

}  // namespace tasks
