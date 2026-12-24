// Display task: owns the panel. It plays the startup animation first (display/boot_screen),
// then the layout engine redraws only widgets whose content changed, 30 to 59 times a second: as often as the page
// can keep up (dash::FramePace).
// Navigation actions (web interface now, a knob later) arrive through the input queue and
// are handled here. A screen that does not start is tried again (dash::Retry); CAN and the web page
// go on meanwhile.

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_system.h>

#include <utility>

#include "app/app_state.h"
#include "app/logs.h"
#include "app/own_heat.h"
#include "app/runtime.h"
#include "app/safe_mode.h"
#include "app/short_starts.h"
#include "app/update_end.h"
#include "dashcore/frame_pace.h"
#include "dashcore/hot_dimmer.h"
#include "dashcore/retry.h"
#include "dashcore/rtc_count.h"
#include "display/boot_screen.h"
#include "display/display_driver.h"
#include "display/layout_engine.h"
#include "display/wifi_screen.h"
#include "input/nav_input.h"
#include "tasks.h"
#include "watchdog.h"

namespace tasks {
namespace {

// An update that was late is made up for by the next ones, but no more than this: not a whole page that had
// to be read.
constexpr TickType_t kMostBehind = pdMS_TO_TICKS(100);
constexpr int kBrightnessStep = 32;
constexpr int kBrightnessMin = 8;

// `test displayfail <n>`: the starts of the screen that fail after the restart.
RTC_NOINIT_ATTR dash::RtcCount rtcFailStarts;

// The panel's brightness: what was chosen, or less while the dashboard is hot. Only what was chosen is ever saved.
class Brightness {
public:
    // `sent`: what the panel has. It started a while ago, and something else can be chosen by now.
    Brightness(const DisplayConfig& cfg, uint8_t sent) : chosen_(cfg.brightness), sent_(sent), hot_(cfg.hot) {}
    void choose(uint8_t level) { chosen_ = level; }
    void update(DisplayDriver& display, uint32_t nowMs) {
        if (app::requests.hotSettings.exchange(false)) hot_ = app::getConfig().display.hot;
        dimmer_.update(hot_, app::ownHeat(), nowMs);
        const bool dims = dimmer_.dims(chosen_);
        if (app::status.displayDimmed.exchange(dims) != dims) {
            app::logf(dims ? "[display] hot (%.0f C): the screen is dimmed" : "[display] as bright as chosen again", double(app::ownHeat()));
        }
        const uint8_t level = dimmer_.brightness(chosen_);
        if (std::exchange(sent_, level) != level) display.setBrightness(level);
    }

private:
    uint8_t chosen_, sent_;
    dash::HotConfig hot_;
    dash::HotDimmer dimmer_;
};

void changeBrightness(Brightness& brightness, int delta) {
    int level = int(app::getConfig().display.brightness) + delta;
    level = level < kBrightnessMin ? kBrightnessMin : (level > 255 ? 255 : level);
    const uint8_t value = uint8_t(level);
    brightness.choose(value);
    app::updateConfigLater([&](DeviceConfig& c) { c.display.brightness = value; });
}

// A mark by hand is kept a moment later: a finger that stays on the screen turns out to mean "record", and
// not a mark (dash::GestureReader: 2.5 s against 0.8).
constexpr uint32_t kMarkWaitsMs = 2200;
struct {
    bool waits = false;
    uint32_t atMs = 0;
    uint32_t count = 0;  // since the start
} hand;

// The page that was swiped to. While the settings are written (up to a second) it cannot be shown yet: the screen goes on, and
// tries again after every update.
dash::PageWish pageWish;

void showWishedPage(uint32_t nowMs) {
    if (!pageWish.waits()) return;
    if (app::showPage(pageWish.page(), 0)) pageWish.shown();
    else if (pageWish.tooLate(nowMs)) app::logf("[display] page change not possible right now");
}

void handleNav(dash::NavAction a, Brightness& brightness, LayoutEngine& screen) {
    switch (a) {
        case dash::NavAction::Left:
        case dash::NavAction::Right: {
            const auto rt = app::runtime();
            if (!rt) return;
            const uint8_t count = uint8_t(rt->screen.pages.size());
            const uint8_t from = pageWish.waits() ? pageWish.page() : app::shownPage(*rt);
            pageWish.ask(dash::pageAfter(a, from, count), millis());
            showWishedPage(millis());
            break;
        }
        case dash::NavAction::Up: changeBrightness(brightness, kBrightnessStep); break;
        case dash::NavAction::Down: changeBrightness(brightness, -kBrightnessStep); break;
        case dash::NavAction::Click: {
            if (const size_t n = screen.acknowledgeAlerts()) {
                app::logf("[display] flashing stopped (%u alert%s)", unsigned(n), n == 1 ? "" : "s");
            } else if (const size_t peaks = screen.clearPeaks()) {
                app::logf("[display] highest and lowest values start again (%u)", unsigned(peaks));
            }
            break;
        }
        case dash::NavAction::Mark: {
            if (!logs::running()) {
                screen.say(logs::recording() ? "No values yet" : "Hold on to record", millis());
                break;
            }
            hand.waits = true;
            hand.atMs = millis();
            screen.say("Mark " + std::to_string(hand.count + 1), hand.atMs);
            break;
        }
        case dash::NavAction::Record: {
            hand.waits = false;
            const bool on = !logs::recording();
            logs::record(on);
            screen.say(logs::recording() != on ? "No logs now" : (on ? "Recording" : "Recording stopped"), millis());
            break;
        }
    }
}

// The finger did not stay to record.
void keepMark(uint32_t nowMs) {
    if (!hand.waits || !dash::msElapsed(nowMs, hand.atMs, kMarkWaitsMs)) return;
    hand.waits = false;
    ++hand.count;
    logs::mark(dash::LogMark::Kind::Hand, "", hand.atMs);
}

uint32_t takeTestFailures() {
    const uint32_t n = esp_reset_reason() == ESP_RST_SW && rtcFailStarts.valid() ? rtcFailStarts.count : 0;
    rtcFailStarts.set(0);
    return n;
}

// Returns once the screen works, however long that takes. True when it did at the first try. There is
// no heartbeat until then: new firmware on trial whose screen does not start is not kept
// (dash::FirmwareTrial).
bool startScreen(DisplayDriver& display, const DisplayConfig& cfg) {
    dash::Retry retry;
    uint32_t testFailures = takeTestFailures();
    for (;;) {
        bool works = display.begin(cfg);
        if (works && testFailures > 0) {
            --testFailures;
            app::logf("[display] test: this start fails");
            display.end();
            works = false;
        }
        if (works) break;
        retry.failed(millis());
        app::status.displayStartFailures.fetch_add(1);
        if (retry.worthALine()) {
            app::logf("[display] the screen did not start (panel %s; 'config' shows the pins); trying again in %lu s",
                      panelTypeName(cfg.panel), (unsigned long)(dash::Retry::delayAfter(retry.failures()) / 1000));
        }
        while (!retry.attemptDue(millis())) vTaskDelay(pdMS_TO_TICKS(50));
    }
    if (!retry.failing()) return true;
    app::logf("[display] the screen started after %lu failed attempts", (unsigned long)retry.failures());
    return false;
}

void displayTask(void*) {
    static DisplayDriver display;
    const DisplayConfig cfg = app::getConfig().display;

    const bool atOnce = startScreen(display, cfg);
    app::logf("[display] %s (ID 0x%02X%s) %ux%u%s, rotation %u deg, offset %d,%d ready",
              panelTypeName(display.panel()), display.chipId(),
              cfg.panel == PanelType::Auto ? ", detected" : ", set in config", cfg.width, cfg.height,
              cfg.round ? " round" : "", cfg.rotation * 90u, display.offsetX(), display.offsetY());
    if (!display.answered() && cfg.panel == PanelType::Auto) {
        app::logf("[display] no ID from the controller: taken for a CO5300, which never gives one. A panel that is not "
                  "connected looks the same");
    }

    bool sweep = false;
    if (atOnce) {
        const auto rt = app::runtime();
        const dash::StartupConfig startup = rt ? rt->screen.startup : dash::StartupConfig{};
        bootscreen::play(display, startup);
        // Not when something is wrong: the values count then.
        sweep = startup.sweep && bootscreen::resetAllowsAnimation() && !app::safeMode() && !app::offersNewPassword();
    } else {
        // Late: the pages with their alerts go first. What was pressed for a dark screen is forgotten.
        for (dash::NavAction a; input::poll(a);) {}
    }

    static LayoutEngine screen;
    screen.begin(display);
    if (sweep) screen.sweepNeedles();
    static WifiScreen wifi;
    if (app::offersNewPassword()) wifi.offerNewPassword();
    bool wifiShown = false;

    Brightness brightness(app::getConfig().display, cfg.brightness);
    dash::FramePace pace;
    pace.begin(millis());
    uint32_t pages = screen.pagesShown();
    TickType_t last = xTaskGetTickCount();
    watchdog::watchThisTask("display");
    for (;;) {
        watchdog::feed();
        watchdog::hangIfAsked(watchdog::Task::Display);
        app::status.displayBeat.beat(millis());
        const int16_t b = app::requests.brightness.exchange(-1);
        if (b >= 0) brightness.choose(uint8_t(b));
        const int8_t rot = app::requests.rotation.exchange(-1);
        if (rot >= 0 && uint8_t(rot & 3) != display.rotation()) {
            display.setRotation(uint8_t(rot));
            screen.invalidate();
        }
        dash::NavAction a;
        for (int i = 0; i < 8 && input::poll(a); ++i) {
            if (!wifi.dismiss()) handleNav(a, brightness, screen);
        }
        showWishedPage(millis());
        keepMark(millis());
        brightness.update(display, millis());

        const uint32_t t0 = micros();
        if (wifi.update(display, millis())) {
            wifiShown = true;
        } else {
            if (wifiShown) screen.invalidate();  // the page has to be drawn again
            wifiShown = false;
            screen.update(millis(), pace.periodMs());
        }
        const uint32_t took = micros() - t0;
        app::updateEnded();
        app::status.displayLoops.fetch_add(1, std::memory_order_relaxed);
        if (took > pace.periodMs() * 1000) app::status.displayOver.fetch_add(1, std::memory_order_relaxed);
        if (took > app::status.displayMaxUs.load(std::memory_order_relaxed)) app::status.displayMaxUs.store(took);
        if (std::exchange(pages, screen.pagesShown()) != screen.pagesShown()) pace.begin(millis());
        else pace.updated(millis(), took);
        app::status.displayPeriodMs.store(uint8_t(pace.periodMs()), std::memory_order_relaxed);
        const TickType_t behind = xTaskGetTickCount() - last;
        if (behind > kMostBehind) last += behind - kMostBehind;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(pace.periodMs()));
    }
}

}  // namespace

void displayFailStarts(uint32_t n) { rtcFailStarts.set(n); }

void startDisplay() {
    xTaskCreatePinnedToCore(displayTask, "display", 8192, nullptr, kDisplayPriority, nullptr,
                            kDisplayCore);
}

}  // namespace tasks
