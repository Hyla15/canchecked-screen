#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>

#include <atomic>
#include <functional>

#include "app/lock.h"
#include "config/device_config.h"
#include "dashcore/can_frame.h"
#include "dashcore/frame_stats.h"
#include "dashcore/heartbeat.h"
#include "dashcore/latest.h"
#include "dashcore/own_value_feed.h"
#include "dashcore/value_table.h"

// State shared between the FreeRTOS tasks. Ownership rules:
//  - values:      written only by the CAN task, read by display (and later web) tasks.
//  - motion:      put by the motion task, taken by the CAN task, which writes it to values.
//  - frameStats:  guarded by statsMutex.
//  - config:      guarded by configMutex; use getConfig()/updateConfig().
//  - status:      atomics, written by the CAN task.
namespace app {

// Number of value-table slots for what comes from the CAN bus. Which value lives in which slot is
// decided by the active profile (see app/runtime.h and dash::ValueCatalog). The values that do not
// come from there have their own slots after these (dash::kMaxOwnValues).
constexpr size_t kSlotCount = 64;

// How long a value stays valid without a new frame before the screen shows "--" (a slow
// message gets more: dash::ValueTable::read).
constexpr uint32_t kStaleAfterMs = 500;
constexpr uint32_t kSaveAgainMs = 30000;  // after a save of the settings that did not work

// Errors: too many, so it only listens (dash::BusGuard). Failed: the controller did not start; the
// CAN task tries again (dash::CanRetry).
enum class CanState : uint8_t { Stopped, Detecting, Running, ListenOnly, Errors, BusOff, Failed };
enum class LogMode : uint8_t { Off, Summary, Raw };

struct Status {
    std::atomic<uint8_t> canState{uint8_t(CanState::Stopped)};
    std::atomic<uint32_t> bitrate{0};
    std::atomic<bool> listenOnly{false};
    std::atomic<uint32_t> canWaitS{0};  // state Errors: how long it still listens at least
    std::atomic<bool> canAlone{false};  // and that only the ECU and the dashboard are on the bus (dash::BusCompany)
    std::atomic<uint8_t> canExcuse{0};  // dash::Excuse: trouble on the bus, so a signal that does not come in is no alarm (dash::HeldUp)
    std::atomic<bool> canHeldUp{false};  // and there have been no values for so long that the screen says why
    std::atomic<uint32_t> lastFrameMs{0};
    std::atomic<bool> anyFrame{false};
    std::atomic<uint32_t> framesRx{0};
    std::atomic<uint32_t> canStartFailures{0};  // since the board started
    // The last minute on the bus (dashcore MinuteRate, kept by the CAN task): frames received,
    // bus errors, and how long the window is (up to 60 s, less just after a CAN start).
    std::atomic<uint32_t> minuteFrames{0};
    std::atomic<uint32_t> minuteErrors{0};
    std::atomic<uint32_t> minuteMs{0};
    std::atomic<uint32_t> logDrops{0};
    // The display task, for "stats": how long its updates take and how the page background
    // keeps up.
    std::atomic<uint32_t> displayStartFailures{0};  // since the board started
    std::atomic<uint32_t> displayLoops{0};
    std::atomic<uint32_t> displayOver{0};   // updates that took longer than the period they had
    std::atomic<bool> displayDimmed{false};   // it is hot (dash::HotDimmer)
    std::atomic<uint8_t> displayPeriodMs{0};  // now (dash::FramePace)
    std::atomic<uint32_t> displayMaxUs{0};  // longest update since the last "stats"
    // The loops of the CAN and the display task: their longest pauses (`stats`), the measure
    // for the task watchdog.
    dash::Heartbeat canBeat;
    dash::Heartbeat displayBeat;
    std::atomic<uint32_t> bgBytes{0};       // PSRAM of the page background (0: a plain colour)
    std::atomic<uint32_t> gifFrames{0};     // frames of its GIF shown
    std::atomic<uint32_t> gifSkipped{0};    // and left out, to keep the GIF's pace
    std::atomic<uint32_t> gifWaits{0};      // times it waited for a frame that was not read yet
    std::atomic<uint32_t> animalSteps{0};   // moves of its animal
};

struct Requests {
    std::atomic<bool> canRestart{false};  // re-read CAN settings, re-detect bitrate if auto
    std::atomic<bool> demo{false};        // fake values instead of CAN data
    std::atomic<uint8_t> logMode{uint8_t(LogMode::Summary)};
    std::atomic<int16_t> brightness{-1};  // >=0: apply to the panel, then reset to -1
    std::atomic<bool> hotSettings{false};  // the display's DisplayConfig::hot is another one
    std::atomic<int8_t> rotation{-1};     // >=0: quarter turns to use now, then reset to -1
    std::atomic<uint32_t> restartAtMs{0}; // !=0: restart at this millis() (requestRestart)
    std::atomic<uint32_t> backgrounds{0}; // counts changes to the background files (reload them)
    std::atomic<bool> failPieceRead{false};  // test (`test readfail`): the next piece read fails
};

extern dash::ValueTable values;
extern dash::Latest<dash::MotionReading> motion;
extern dash::FrameStats frameStats;
extern SemaphoreHandle_t statsMutex;
extern QueueHandle_t rawLogQueue;  // dash::CanFrame items, filled only in LogMode::Raw
extern Status status;
extern Requests requests;

// Whether CAN frames come in now: of any message, also one that the profile does not know.
bool framesComeIn(uint32_t nowMs);

// The reading of `slot` (-1: none) into `value`, when it is fresh.
bool readFresh(int slot, uint32_t nowMs, float& value);

void init(const DeviceConfig& initial);

DeviceConfig getConfig();
// Applies `change` to the shared config under the mutex and saves it to LittleFS.
bool updateConfig(const std::function<void(DeviceConfig&)>& change);

// Same, but saves a moment later (flushConfig), for settings that change in quick steps
// such as brightness from a knob.
void updateConfigLater(const std::function<void(DeviceConfig&)>& change);

// Saves the config if updateConfigLater() changed it and it has been quiet for a moment.
void flushConfig(uint32_t nowMs);

// Restarts the dashboard in `delayMs` (the net task does, once the settings are saved).
void requestRestart(uint32_t delayMs);

const char* canStateName(CanState s);

// Queues a log line for the serial log task, so time-critical tasks never block on the
// USB serial port. Lines that do not fit in the queue are dropped (and counted).
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// Pops one queued log line into `buf`. Returns false when the queue is empty.
bool popLogLine(char* buf, size_t len);

constexpr size_t kLogLineLen = 160;

}  // namespace app
