// Display task: owns the panel. It plays the startup animation first (display/boot_screen),
// then the layout engine redraws only widgets whose content changed, at ~30 fps.
// Navigation actions (web interface now, a knob later) arrive through the input queue and
// are handled here.

#include <Arduino.h>

#include "app/app_state.h"
#include "app/runtime.h"
#include "app/short_starts.h"
#include "display/boot_screen.h"
#include "display/display_driver.h"
#include "display/layout_engine.h"
#include "display/wifi_screen.h"
#include "input/nav_input.h"
#include "tasks.h"
#include "watchdog.h"

namespace tasks {
namespace {

constexpr uint32_t kFramePeriodMs = LayoutEngine::kPeriodMs;
constexpr int kBrightnessStep = 32;
constexpr int kBrightnessMin = 8;

void changeBrightness(DisplayDriver& display, int delta) {
    int level = int(app::getConfig().display.brightness) + delta;
    level = level < kBrightnessMin ? kBrightnessMin : (level > 255 ? 255 : level);
    const uint8_t value = uint8_t(level);
    display.setBrightness(value);
    app::updateConfigLater([&](DeviceConfig& c) { c.display.brightness = value; });
}

void handleNav(dash::NavAction a, DisplayDriver& display, LayoutEngine& screen) {
    switch (a) {
        case dash::NavAction::Left:
        case dash::NavAction::Right: {
            const auto rt = app::runtime();
            if (!rt) return;
            const uint8_t count = uint8_t(rt->screen.pages.size());
            const uint8_t next = dash::pageAfter(a, rt->screen.activePage, count);
            if (!app::showPage(next)) app::logf("[display] page change not possible right now");
            break;
        }
        case dash::NavAction::Up: changeBrightness(display, kBrightnessStep); break;
        case dash::NavAction::Down: changeBrightness(display, -kBrightnessStep); break;
        case dash::NavAction::Click: {
            if (const size_t n = screen.acknowledgeAlerts()) {
                app::logf("[display] flashing stopped (%u alert%s)", unsigned(n), n == 1 ? "" : "s");
            } else if (const size_t peaks = screen.clearPeaks()) {
                app::logf("[display] highest and lowest values start again (%u)", unsigned(peaks));
            }
            break;
        }
    }
}

void displayTask(void*) {
    static DisplayDriver display;
    const DisplayConfig cfg = app::getConfig().display;

    if (!display.begin(cfg)) {
        app::logf("[display] init failed (panel %s). Check the pins with 'config'.",
                  panelTypeName(cfg.panel));
        vTaskDelete(nullptr);
        return;
    }
    app::logf("[display] %s (ID 0x%02X%s) %ux%u%s, rotation %u deg, offset %d,%d ready",
              panelTypeName(display.panel()), display.chipId(),
              cfg.panel == PanelType::Auto ? ", detected" : ", set in config", cfg.width, cfg.height,
              cfg.round ? " round" : "", cfg.rotation * 90u, display.offsetX(), display.offsetY());

    {
        const auto rt = app::runtime();
        bootscreen::play(display, rt ? rt->screen.startup : dash::StartupConfig{});
    }

    static LayoutEngine screen;
    screen.begin(display);
    static WifiScreen wifi;
    if (app::offersNewPassword()) wifi.offerNewPassword();
    bool wifiShown = false;

    TickType_t last = xTaskGetTickCount();
    watchdog::watchThisTask("display");
    for (;;) {
        watchdog::feed();
        watchdog::hangIfAsked(watchdog::Task::Display);
        app::status.displayBeat.beat(millis());
        const int16_t b = app::requests.brightness.exchange(-1);
        if (b >= 0) display.setBrightness(uint8_t(b));
        const int8_t rot = app::requests.rotation.exchange(-1);
        if (rot >= 0 && uint8_t(rot & 3) != display.rotation()) {
            display.setRotation(uint8_t(rot));
            screen.invalidate();
        }
        dash::NavAction a;
        for (int i = 0; i < 8 && input::poll(a); ++i) {
            if (!wifi.dismiss()) handleNav(a, display, screen);
        }

        const uint32_t t0 = micros();
        if (wifi.update(display, millis())) {
            wifiShown = true;
        } else {
            if (wifiShown) screen.invalidate();  // the page has to be drawn again
            wifiShown = false;
            screen.update(millis());
        }
        const uint32_t took = micros() - t0;
        app::status.displayLoops.fetch_add(1, std::memory_order_relaxed);
        if (took > kFramePeriodMs * 1000) app::status.displayOver.fetch_add(1, std::memory_order_relaxed);
        if (took > app::status.displayMaxUs.load(std::memory_order_relaxed)) app::status.displayMaxUs.store(took);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(kFramePeriodMs));
    }
}

}  // namespace

void startDisplay() {
    xTaskCreatePinnedToCore(displayTask, "display", 8192, nullptr, kDisplayPriority, nullptr,
                            kDisplayCore);
}

}  // namespace tasks
