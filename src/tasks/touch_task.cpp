// Touch task: reads the touch screen (input/touch_panel) 50 times a second and posts what its
// gestures mean (dash::GestureReader) to the input queue, as the knob and the web page do. It
// runs on core 0 beside the net task, so the CAN and the display task on core 1 never wait for
// it; the display task handles the actions as it handles the knob's.
//
// Whether touch is on and how the picture is turned (device.json "display") are read when a
// finger comes down, so a change on the web page counts from the next touch.

#include <Arduino.h>

#include <atomic>

#include "app/app_state.h"
#include "app/i2c_bus.h"
#include "app/runtime.h"
#include "dashcore/ms_time.h"
#include "dashcore/touch_gestures.h"
#include "dashcore/viewport.h"
#include "input/nav_input.h"
#include "input/touch_panel.h"
#include "tasks.h"

namespace tasks {
namespace {

constexpr uint32_t kReadEveryMs = 20;
constexpr int kStartTries = 10;            // 100 ms apart: the controller may start later than the board
constexpr uint32_t kFailuresToRest = 50;   // readings in a row without an answer: then
constexpr uint32_t kRestMs = 2000;         // try only this seldom, until it answers again

std::atomic<bool> found{false};
std::atomic<uint32_t> gestureCount{0};
std::atomic<uint32_t> readFailures{0};
std::atomic<uint8_t> lastGesture{uint8_t(dash::Gesture::None)};
std::atomic<uint32_t> lastGestureMs{0};

void touchTask(void*) {
    bool ok = false;
    {
        const i2cbus::Hold quiet;  // the motion sensor could keep it from waking
        for (int i = 0; i < kStartTries && !(ok = touchpanel::begin()); ++i) vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (!ok) app::logf("[touch] the touch controller does not answer yet; no touch until it does");
    while (!ok) {  // after a restart it can be deaf for a while (touch_panel.cpp)
        vTaskDelay(pdMS_TO_TICKS(kRestMs));
        ok = touchpanel::begin();
    }
    found.store(true);

    dash::GestureReader reader;
    bool contact = false;  // a finger was on the screen at the last reading
    bool use = false;      // touch was on when this contact began
    bool holds = false;    // and a finger that is held marks and records
    DisplayConfig shape;   // rotation and panel size, read with it
    uint32_t failsInARow = 0;
    uint32_t awakeMs = millis();  // the last finger or nap
    uint32_t setUpMs = awakeMs;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(failsInARow >= kFailuresToRest ? kRestMs : kReadEveryMs));
        uint8_t fingers = 0;
        int16_t px = 0, py = 0;
        // Without an answer it was asleep after all.
        if (!touchpanel::read(fingers, px, py) && !(touchpanel::begin() && touchpanel::read(fingers, px, py))) {
            readFailures.fetch_add(1, std::memory_order_relaxed);
            ++failsInARow;
            continue;
        }
        failsInARow = 0;
        if (fingers > 0 && !contact) {
            shape = app::getConfig().display;
            use = shape.touch;
            const auto rt = app::runtime();
            holds = rt && rt->screen.log.touch;
            if (!use) reader.reset();
        }
        contact = fingers > 0;
        if (contact) awakeMs = millis();
        else if (millis() - awakeMs >= touchpanel::kNapEveryMs) {
            touchpanel::nap();
            awakeMs = millis();
        } else if (millis() - setUpMs >= touchpanel::kSetUpEveryMs) {
            touchpanel::begin();
            setUpMs = millis();
        }
        if (!use) continue;

        int16_t x = 0, y = 0;
        dash::rotatePointFromPanel(px, py, shape.rotation, int16_t(shape.width), int16_t(shape.height), x, y);
        const uint32_t now = millis();
        const dash::Gesture g = reader.update(fingers, x, y, now);
        dash::NavAction action;
        if (!dash::navActionFor(g, action)) continue;
        if (!holds && (g == dash::Gesture::Press || g == dash::Gesture::LongPress)) continue;
        if (!input::post(action)) continue;  // the queue is full: the display task is busy
        gestureCount.fetch_add(1, std::memory_order_relaxed);
        lastGesture.store(uint8_t(g));
        lastGestureMs.store(now);
        if (g != dash::Gesture::HoldUp && g != dash::Gesture::HoldDown) {
            app::logf("[touch] %s at %d,%d on the screen: %s", dash::gestureName(g), x, y,
                      dash::navActionName(action));
        }
    }
}

}  // namespace

void startTouch() {
    // 6 KB: a gesture formats a log line (vsnprintf) and copies the device settings.
    xTaskCreatePinnedToCore(touchTask, "touch", 6144, nullptr, kTouchPriority, nullptr, kTouchCore);
}

TouchStatus touchStatus() {
    TouchStatus s;
    s.found = found.load();
    s.gestures = gestureCount.load();
    s.readFailures = readFailures.load();
    s.last = dash::Gesture(lastGesture.load());
    s.lastAgoMs = s.gestures == 0 ? 0 : dash::msAge(millis(), lastGestureMs.load());
    return s;
}

}  // namespace tasks
