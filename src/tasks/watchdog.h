#pragma once

#include <esp_task_wdt.h>

#include <cstdint>

// ESP-IDF's task watchdog on the CAN and the display task: when one of their loops does not
// come round for kTimeoutMs, the board restarts (a panic with a core dump; it counts for the
// safe mode) instead of showing frozen values.
//
// Measured on the board (2026-12-15, `stats` "Tasks"): the longest pauses were CAN 364 ms
// (a DBC upload) and display 1.5 s (`bench.py soak --load` with Haltech at 1 Mbit/s: web
// requests, page switches and profile writes at once). Bitrate detection holds the CAN loop
// up to about 1.3 s. 10 s is more than 6 times the worst of these.
//
// The idle task of core 0, which Arduino's sdkconfig watches, is left out: it only says that
// core 0 (Wi-Fi, the web server, updates) is busy, not that something hangs. The stress test
// showed it: the TLS handshake of an update check took more than 10 s next to two browsers
// that kept loading, and the board restarted with CAN and the screen working fine.
namespace tasks::watchdog {

constexpr uint32_t kTimeoutMs = 10000;

// setup(), before the tasks start: the timeout, and only the tasks that call watchThisTask().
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
