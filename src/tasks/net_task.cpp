// Net task (core 0): Wi-Fi with the captive portal, the web server, live values for the
// web page, delayed saves, confirming a new firmware, restarting after an update, and the
// clock's internet time and RTC.

#include <Arduino.h>

#include "app/app_state.h"
#include "app/logs.h"
#include "app/maps.h"
#include "app/own_heat.h"
#include "app/runtime.h"
#include "app/safe_mode.h"
#include "app/short_starts.h"
#include "clock/wallclock.h"
#include "dashcore/ms_time.h"
#include "dashcore/retry.h"
#include "net/wifi_manager.h"
#include "ota/online_update.h"
#include "ota/ota.h"
#include "tasks.h"
#include "web/server.h"

namespace tasks {
namespace {

constexpr uint32_t kLoopMs = 20;

void netTask(void*) {
    net::begin();
    dash::Retry webRetry;
    const auto startWeb = [&webRetry] {
        if (web::start()) return webRetry.started();
        webRetry.failed(millis());
        if (webRetry.worthALine()) app::logf("[web] no web interface yet; the dashboard itself keeps running");
    };
    startWeb();

    TickType_t last = xTaskGetTickCount();
    for (;;) {
        const uint32_t now = millis();
        net::loop(now);
        if (webRetry.failing() && webRetry.attemptDue(now)) startWeb();
        web::tick(now);
        app::flushPendingSaves(now);
        app::ownHeatTick(now);
        maps::loop(now);
        app::crashGuardTick(now);
        app::shortStartsTick(now);
        ota::confirmIfPending(now, web::startedMs());
        online::loop(now);
        wallclock::loop(now, net::status().sta == net::StaState::Connected);

        const uint32_t restartAt = app::requests.restartAtMs.load();
        if (restartAt != 0 && dash::msReached(now, restartAt)) {
            app::flushPendingSaves(now + 60000);  // write anything still waiting
            maps::saveAll();
            logs::finish();
            app::logf("[system] restarting");
            delay(200);  // let the serial log task print it
            ESP.restart();
        }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(kLoopMs));
    }
}

}  // namespace

void startNet() {
    xTaskCreatePinnedToCore(netTask, "net", 8192, nullptr, kNetPriority, nullptr, kNetCore);
}

}  // namespace tasks
