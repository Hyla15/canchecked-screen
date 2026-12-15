#pragma once

#include <esp_task_wdt.h>

#include <cstdint>

// ESP-IDF's task watchdog on the CAN and the display task: when one of their loops does not
// come round for kTimeoutMs, the board restarts (a panic with a core dump; it counts for the
// safe mode) instead of showing frozen values.
//
// Measured on the board (2026-12-15, `stats` "Tasks", with ME442 traffic): the longest pauses
// were CAN 364 ms and display 456 ms, during a DBC upload; a firmware upload, page switches
// and backgrounds stayed below 410 ms. Bitrate detection holds the CAN loop up to about
// 1.3 s. 10 s is the floor of the plan and more than 7 times the worst of these.
namespace tasks::watchdog {

constexpr uint32_t kTimeoutMs = 10000;

// setup(), before the tasks start: the timeout. The idle task of core 0 stays watched, as the
// sdkconfig has it.
void begin();

// From the task itself, just before its loop; then feed() every round.
void watchThisTask(const char* name);
inline void feed() { esp_task_wdt_reset(); }

// Test hook (console `test hang can|display`): that task stops for 30 s, and the watchdog
// restarts the board after kTimeoutMs.
enum class Task : uint8_t { None, Can, Display };
void requestHang(Task t);
void hangIfAsked(Task self);

}  // namespace tasks::watchdog
