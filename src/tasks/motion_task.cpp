// Motion task: reads the board's acceleration sensor (input/motion_sensor) 100 times a second and makes
// the G-forces of the car of it (dashcore/motion.h). It runs on core 0 beside the touch task, so the
// CAN and the display task on core 1 never wait for it. A reading takes the I2C bus for less than half a
// millisecond, which the touch task and the clock share.
//
// Only the CAN task writes to app::values: this task leaves its newest reading in app::motion, which
// neither of them waits for. Without a sensor, or before it is levelled, there is no reading, and the
// G-forces show "--".

#include <Arduino.h>

#include <atomic>

#include "app/app_state.h"
#include "app/runtime.h"
#include "dashcore/channels.h"
#include "dashcore/motion.h"
#include "dashcore/ms_time.h"
#include "input/motion_sensor.h"
#include "tasks.h"

namespace tasks {
namespace {

constexpr uint32_t kReadEveryMs = 10;
constexpr int kStartTries = 10;            // 100 ms apart
constexpr uint32_t kFailuresToRest = 50;   // readings in a row without an answer: then
constexpr uint32_t kRestMs = 2000;         // it is set up again, and this seldom
constexpr uint32_t kSameToFail = 50;       // its lowest bits always move: it is off, or was reset

SemaphoreHandle_t mutex = nullptr;  // for `watch` and `status`
dash::StillWatch watch;
MotionStatus status;
std::atomic<bool> settingsChanged{true};

// The settings that the readings go through.
struct Setup {
    dash::MotionFrame frame;
    bool levelled = false;
};

Setup readSetup(dash::MotionSmoother& smoother) {
    const DeviceConfig cfg = app::getConfig();
    Setup s;
    s.levelled = cfg.motion.levelled;
    smoother.setFilter(cfg.motion.filter);
    if (s.levelled) {
        const auto board = dash::sensorOnBoard(motionsensor::kOut, motionsensor::kPanelTop, cfg.display.rotation);
        s.frame = dash::MotionFrame(cfg.motion.rest, float(cfg.motion.turn), board);
    }
    return s;
}

void motionTask(void*) {
    bool ok = false;
    for (int i = 0; i < kStartTries && !(ok = motionsensor::begin()); ++i) vTaskDelay(pdMS_TO_TICKS(100));
    if (!ok) {
        app::logf("[motion] no motion sensor found; no G-forces");
        vTaskDelete(nullptr);
        return;
    }
    app::logf("[motion] sensor at 0x%02X", motionsensor::address());

    dash::MotionSmoother smoother;
    Setup setup;
    dash::Vec3 last;
    uint32_t failsInARow = 0, sameInARow = 0;
    TickType_t due = xTaskGetTickCount();
    for (;;) {
        if (failsInARow >= kFailuresToRest) {
            {
                app::Lock lock(mutex);
                status.works = false;
                watch.reset();
            }
            vTaskDelay(pdMS_TO_TICKS(kRestMs));
            if (!motionsensor::begin()) continue;
            smoother.reset();
            failsInARow = sameInARow = 0;
            due = xTaskGetTickCount();
        }
        xTaskDelayUntil(&due, pdMS_TO_TICKS(kReadEveryMs));
        if (settingsChanged.exchange(false)) setup = readSetup(smoother);

        dash::Vec3 g;
        const bool answered = motionsensor::read(g);
        const uint32_t now = millis();
        if (answered) {
            const bool same = g.x == last.x && g.y == last.y && g.z == last.z;
            sameInARow = same ? sameInARow + 1 : 0;
            last = g;
        }
        if (!answered || sameInARow >= kSameToFail) {
            if (sameInARow >= kSameToFail) failsInARow = kFailuresToRest;
            else ++failsInARow;
            app::Lock lock(mutex);
            ++status.readFailures;
            continue;
        }
        failsInARow = 0;

        const dash::Vec3 smooth = smoother.update(g, now);
        dash::MotionReading forces;
        const bool valid = setup.levelled && setup.frame.valid();
        if (valid) {
            forces = setup.frame.forces(smooth, now);
            app::motion.put(forces);
        }
        app::Lock lock(mutex);
        watch.add(g, now);
        status.works = true;
        ++status.readings;
        status.measured = smooth;
        status.hasForces = valid;
        status.forces = forces;
    }
}

}  // namespace

void startMotion() {
    mutex = xSemaphoreCreateMutex();
    // 4 KB: a change of the settings copies them, and a log line is formatted (vsnprintf).
    xTaskCreatePinnedToCore(motionTask, "motion", 4096, nullptr, kMotionPriority, nullptr, kMotionCore);
}

void motionSettingsChanged() { settingsChanged.store(true); }

MotionStatus motionStatus() {
    app::Lock lock(mutex);
    MotionStatus s = status;
    s.address = motionsensor::address();
    s.still = watch.still();
    return s;
}

dash::LevelProblem levelMotion(dash::Vec3& rest) {
    dash::ValueReading speed;
    if (!app::requests.demo.load()) {  // the speed of the demo says nothing about the car
        const auto rt = app::runtime();
        const int slot = rt ? rt->profile.catalog.findChannel(dash::Channel::Speed) : -1;
        if (slot >= 0) speed = app::values.read(size_t(slot), millis(), app::kStaleAfterMs);
    }
    app::Lock lock(mutex);
    rest = watch.mean();
    return dash::levelProblem(status.works, watch, speed);
}

}  // namespace tasks
