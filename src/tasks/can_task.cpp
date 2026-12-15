// CAN task: owns the TWAI driver, decodes frames into the value table with the decode
// table of the active profile, keeps per-ID statistics and guards the bus against a wrong
// bitrate.

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_system.h>

#include <atomic>
#include <cmath>
#include <memory>

#include "app/app_state.h"
#include "app/runtime.h"
#include "can/bitrate_detect.h"
#include "can/can_driver.h"
#include "dashcore/bus_errors.h"
#include "dashcore/can_retry.h"
#include "dashcore/ms_time.h"
#include "ota/ota.h"
#include "tasks.h"
#include "watchdog.h"
#include "twai_diag.h"

namespace tasks {
namespace {

using RuntimePtr = std::shared_ptr<const app::Runtime>;

// In normal mode a wrong bitrate makes the controller send error frames, which disturbs the
// ECU. So CAN starts listen-only and acknowledges frames only after a window of clean ones at
// that bitrate; and if a window in normal mode has errors but no valid frame, it listens again.
constexpr uint32_t kWatchdogWindowMs = 1000;
constexpr uint32_t kWatchdogMinErrors = 20;
constexpr uint32_t kRedetectIntervalMs = 5000;

CanDriver* driver = nullptr;

// A controller that does not start is tried again (dash::CanRetry); the last resort is a board
// restart. This word in RTC memory (kept across a software restart, not across a power cycle)
// says the last restart was one for CAN and CAN has not worked since: the next one then waits
// 10 minutes, so the board never restarts in a loop.
constexpr uint32_t kRestartedForCan = 0xCA2B007Du;
RTC_NOINIT_ATTR uint32_t rtcCanRestart;
dash::CanRetry retry;

// The console's `test canfail <n>`: starts that fail on purpose. Kept in RTC memory too (with
// its complement as a check), so the test goes on after a restart for CAN and shows the
// 10-minute limit; a power cycle or any other reset clears it.
constexpr uint32_t kMaxFailStarts = 100;
RTC_NOINIT_ATTR uint32_t rtcFailStarts;
RTC_NOINIT_ATTR uint32_t rtcFailStartsCheck;
std::atomic<uint32_t> failStarts{0};

void storeFailStarts(uint32_t n) {
    failStarts.store(n);
    rtcFailStarts = n;
    rtcFailStartsCheck = ~n;
}

struct BusControl {
    uint32_t bitrate = 500000;      // from the active profile
    bool autoBitrate = true;
    bool listenFirst = true;        // listen-only until a window of clean frames
    bool forcedListenOnly = false;  // set by the watchdog: wrong bitrate
    uint32_t windowStartMs = 0;
    uint32_t windowFrames = 0;
    uint32_t windowErrors = 0;
    uint32_t lastRedetectMs = 0;
    bool busOff = false;            // since busOffSinceMs, recovering
    uint32_t busOffSinceMs = 0;
    dash::MinuteRate minute;        // frames and errors of the last minute, for the status
};

// The console's `timing` command: sample point and SJW instead of the driver's (0: its own).
std::atomic<uint16_t> timingSamplePermille{0};
std::atomic<uint8_t> timingSjw{0};

void publishMinute(const dash::MinuteRate& m) {
    const dash::MinuteRate::Window w = m.window();
    app::status.minuteFrames.store(w.frames);
    app::status.minuteErrors.store(w.errors);
    app::status.minuteMs.store(w.ms);
}

void setState(app::CanState s) { app::status.canState.store(uint8_t(s)); }

void publishRunning(const CanDriver& d) {
    app::status.bitrate.store(d.bitrate());
    app::status.listenOnly.store(d.listenOnly());
    setState(d.listenOnly() ? app::CanState::ListenOnly : app::CanState::Running);
}

void startFailed(const CanConfig& cfg, esp_err_t err) {
    const uint32_t now = millis();
    retry.failed(now);
    app::status.canStartFailures.fetch_add(1);
    setState(app::CanState::Failed);
    if (retry.failures() <= 4 || retry.failures() % 30 == 0) {  // not every 10 s for hours
        app::logf("[can] the CAN controller did not start (tx=%d rx=%d, %s); trying again in %lu s",
                  cfg.txPin, cfg.rxPin, esp_err_to_name(err),
                  (unsigned long)(dash::CanRetry::delayAfter(retry.failures()) / 1000));
    }
}

void startWorked() {
    if (retry.failing()) {
        app::logf("[can] the CAN controller started after %lu failed attempts", (unsigned long)retry.failures());
    }
    retry.started();
    rtcCanRestart = 0;
}

// The last resort: restart the board, unless an update is running (it restarts the board
// itself) or a restart is coming anyway.
void restartForCan(uint32_t now) {
    if (ota::uploading() || app::requests.restartAtMs.load() != 0) return;
    app::logf("[can] the CAN controller has not started for %lu s: restarting the dashboard%s",
              (unsigned long)(retry.restartedForCan() ? dash::CanRetry::kRestartAgainAfterMs / 1000
                                                      : dash::CanRetry::kRestartAfterMs / 1000),
              retry.restartedForCan() ? "" : " (the next restart for CAN waits 10 minutes)");
    rtcCanRestart = kRestartedForCan;
    app::requests.restartAtMs.store((now + 500) | 1u);  // the net task saves settings first
}

bool startBus(CanDriver& d, BusControl& bc, bool allowAuto) {
    const CanConfig cfg = app::getConfig().can;
    uint32_t rate = bc.bitrate;

    if (failStarts.load() > 0) {
        storeFailStarts(failStarts.load() - 1);
        d.stop();
        app::logf("[can] test: this start fails");
        startFailed(cfg, ESP_FAIL);
        return false;
    }

    if (bc.autoBitrate && allowAuto) {
        setState(app::CanState::Detecting);
        bitrate::Result r = bitrate::detect(d, cfg.txPin, cfg.rxPin);
        for (size_t i = 0; i < r.probeCount; ++i) app::logf("[can] probe %s", bitrate::describe(r.probes[i]).c_str());
        if (r.found) {
            // Clean frames mean another node ACKs at this bitrate: normal mode is safe.
            rate = r.bitrate;
            bc.forcedListenOnly = false;
            bc.listenFirst = false;
            app::logf("[can] detected %lu kbit/s", (unsigned long)(rate / 1000));
        } else {
            app::logf("[can] no clean frames; using the profile's %lu kbit/s",
                      (unsigned long)(rate / 1000));
        }
    }

    const bool listenOnly = cfg.listenOnly || bc.forcedListenOnly || bc.listenFirst;
    dash::BitTiming timing;
    const bool ownTiming = timingSamplePermille.load() != 0 &&
                           dash::makeBitTiming(getApbFrequency(), rate, timingSamplePermille.load(), timingSjw.load(), timing);
    if (!d.start(cfg.txPin, cfg.rxPin, rate, listenOnly, ownTiming ? &timing : nullptr)) {
        startFailed(cfg, d.lastError());
        return false;
    }
    startWorked();
    d.resetCounters();
    bc.busOff = false;
    bc.windowStartMs = millis();
    bc.windowFrames = 0;
    bc.windowErrors = 0;
    bc.minute.reset(bc.windowStartMs, 0, 0);
    publishMinute(bc.minute);
    publishRunning(d);
    app::logf("[can] running at %lu kbit/s, %s", (unsigned long)(rate / 1000),
              listenOnly ? "listen-only" : "normal mode (ACK, no transmit)");
    return true;
}

void processFrame(const dash::CanFrame& f, const app::Runtime& rt, bool demo) {
    if (xSemaphoreTake(app::statsMutex, pdMS_TO_TICKS(5)) == pdTRUE) {
        app::frameStats.record(f);
        xSemaphoreGive(app::statsMutex);
    }

    if (!demo) rt.profile.table.decode(f, app::values, f.timestampMs);

    app::status.lastFrameMs.store(f.timestampMs);
    app::status.anyFrame.store(true);
    app::status.framesRx.fetch_add(1);

    if (app::LogMode(app::requests.logMode.load()) == app::LogMode::Raw) {
        if (xQueueSend(app::rawLogQueue, &f, 0) != pdTRUE) app::status.logDrops.fetch_add(1);
    }
}

// Plausible, recognisable motion for every value, so layouts can be judged on the bench.
float demoValue(dash::Channel ch, float t, float rpm) {
    using dash::Channel;
    const float load = (rpm - 900.0f) / 6100.0f;  // 0..1
    const float pi2 = 2.0f * float(M_PI);
    switch (ch) {
        case Channel::Rpm: return rpm;
        case Channel::Tps: return 100.0f * load;
        case Channel::Map: return 30.0f + 140.0f * load;
        case Channel::Clt: return 85.0f + 10.0f * sinf(t * pi2 / 30.0f);
        case Channel::Iat: return 30.0f + 5.0f * sinf(t * pi2 / 45.0f);
        case Channel::Afr: return 14.7f - 2.5f * load + 0.2f * sinf(t * 3.0f);
        case Channel::Lambda: return (14.7f - 2.5f * load) / 14.7f;
        case Channel::AfrTarget: return 14.7f - 2.5f * load;
        case Channel::LambdaTarget: return (14.7f - 2.5f * load) / 14.7f;
        case Channel::Batt: return 13.9f + 0.2f * sinf(t * pi2 / 20.0f);
        case Channel::IgnAdv: return 10.0f + 25.0f * load;
        case Channel::OilPress: return 150.0f + 350.0f * load;
        case Channel::OilTemp: return 95.0f + 8.0f * sinf(t * pi2 / 60.0f);
        case Channel::FuelPress: return 300.0f + 3.0f * sinf(t * 5.0f);
        case Channel::Egt1: return 400.0f + 450.0f * load;
        case Channel::Gear: return float(1 + (int(t / 6.0f) % 5));
        case Channel::Speed: return 20.0f + 100.0f * load;
        case Channel::ProtectionFlags: return 0.0f;
        case Channel::Count: break;
    }
    return 0.0f;
}

void updateDemo(const app::Runtime& rt, uint32_t now) {
    const float t = float(now) / 1000.0f;
    // RPM sweeps idle..7000 in 8 s.
    const float rpm = 900.0f + 6100.0f * (0.5f - 0.5f * cosf(t * 2.0f * float(M_PI) / 8.0f));
    const auto& entries = rt.profile.catalog.entries();
    for (size_t slot = 0; slot < entries.size(); ++slot) {
        const dash::CatalogEntry& e = entries[slot];
        float v;
        if (e.source.kind == dash::ValueSource::Kind::Channel) {
            v = demoValue(e.source.channel, t, rpm);
        } else {
            v = 50.0f + 50.0f * sinf(t * 0.5f + float(slot));  // anything that moves
        }
        app::values.set(slot, v, now);
    }
}

void watchdog(CanDriver& d, BusControl& bc, uint32_t now) {
    if (!d.running()) return;

    if (d.errorState() == CanDriver::ErrorState::BusOff) {
        setState(app::CanState::BusOff);
        if (!bc.busOff) {
            bc.busOff = true;
            bc.busOffSinceMs = now;
            if (d.recover()) app::logf("[can] bus-off, recovering");
        } else if (dash::msElapsed(now, bc.busOffSinceMs, dash::kBusOffRestartMs)) {
            app::logf("[can] still bus-off after %lu ms: starting CAN again", (unsigned long)dash::kBusOffRestartMs);
            startBus(d, bc, /*allowAuto=*/false);
        }
        return;
    }
    bc.busOff = false;

    if (!dash::msElapsed(now, bc.windowStartMs, kWatchdogWindowMs)) return;
    const CanDriver::Counters c = d.counters();
    const uint32_t frames = c.rxFrames - bc.windowFrames;
    const uint32_t errors = c.busErrors - bc.windowErrors;
    bc.windowFrames = c.rxFrames;
    bc.windowErrors = c.busErrors;
    bc.windowStartMs = now;

    const bool wrongBitrate = frames == 0 && errors >= kWatchdogMinErrors;
    if (wrongBitrate && (bc.listenFirst || !d.listenOnly())) {
        app::logf("[can] %lu bus errors and no valid frame at %lu kbit/s: wrong bitrate or "
                  "wiring. Listening only, so as not to disturb the bus. Set the bitrate with "
                  "'bitrate <125|250|500|1000>'.",
                  (unsigned long)errors, (unsigned long)(d.bitrate() / 1000));
        bc.forcedListenOnly = true;
        bc.lastRedetectMs = now;
        if (bc.listenFirst) {
            bc.listenFirst = false;  // listening already
        } else if (!startBus(d, bc, /*allowAuto=*/false)) {
            return;  // "failed": retried as any start that fails
        }
        setState(app::CanState::Errors);
        return;
    }

    if (bc.listenFirst) {
        if (frames > 0 && errors == 0) {
            bc.listenFirst = false;
            if (!app::getConfig().can.listenOnly) {
                app::logf("[can] clean frames at %lu kbit/s: acknowledging them from now on",
                          (unsigned long)(d.bitrate() / 1000));
                startBus(d, bc, /*allowAuto=*/false);
            }
        }
        return;  // a silent bus, or not yet clean: keep listening
    }

    if (bc.forcedListenOnly) {
        if (frames > 0 && errors == 0) {
            // Clean traffic at this bitrate (another node ACKs): safe to ACK again.
            app::logf("[can] clean frames at %lu kbit/s, back to normal mode",
                      (unsigned long)(d.bitrate() / 1000));
            bc.forcedListenOnly = false;
            startBus(d, bc, /*allowAuto=*/false);
        } else if (bc.autoBitrate && dash::msElapsed(now, bc.lastRedetectMs, kRedetectIntervalMs)) {
            bc.lastRedetectMs = now;
            startBus(d, bc, /*allowAuto=*/true);
            if (d.running() && d.listenOnly() && !app::getConfig().can.listenOnly) {
                setState(app::CanState::Errors);
            }
        } else {
            setState(app::CanState::Errors);
        }
    }
}

void canTask(void*) {
    static CanDriver d(256);
    driver = &d;
    const bool softRestart = esp_reset_reason() == ESP_RST_SW;
    if (softRestart && rtcCanRestart == kRestartedForCan) {
        retry = dash::CanRetry(/*restartedForCan=*/true);
        app::logf("[can] the dashboard was restarted because the CAN controller did not start");
    } else {
        rtcCanRestart = 0;
    }
    const bool testGoesOn = softRestart && rtcFailStartsCheck == ~rtcFailStarts && rtcFailStarts <= kMaxFailStarts;
    storeFailStarts(testGoesOn ? rtcFailStarts : 0);
    if (failStarts.load() > 0) app::logf("[can] test: %lu more starts fail", (unsigned long)failStarts.load());

    RuntimePtr rt = app::runtime();
    uint32_t gen = app::runtimeGeneration();
    BusControl bc;
    bc.bitrate = rt->profile.meta.bitrate;
    bc.autoBitrate = rt->profile.meta.autoBitrate;
    startBus(d, bc, /*allowAuto=*/true);

    uint32_t lastTick = 0;
    uint32_t lastDemo = 0;
    dash::CanFrame f;

    watchdog::watchThisTask("CAN");
    for (;;) {
        watchdog::feed();
        watchdog::hangIfAsked(watchdog::Task::Can);
        bool restart = app::requests.canRestart.exchange(false);

        // A new snapshot. Only a reloaded profile or value list gives the slots another
        // meaning; a page or colour change keeps the values.
        if (app::runtimeGeneration() != gen) {
            gen = app::runtimeGeneration();
            RuntimePtr next = app::runtime();
            if (next->profileGeneration != rt->profileGeneration) {
                app::values.clearAll();
                const dash::ProfileMeta& m = next->profile.meta;
                if (m.bitrate != bc.bitrate || m.autoBitrate != bc.autoBitrate) restart = true;
            }
            rt = std::move(next);
        }
        if (restart) {
            bc = BusControl{};
            bc.bitrate = rt->profile.meta.bitrate;
            bc.autoBitrate = rt->profile.meta.autoBitrate;
            startBus(d, bc, /*allowAuto=*/true);
        }

        const bool demo = app::requests.demo.load();
        if (d.running() && d.receive(f, pdMS_TO_TICKS(5))) {
            processFrame(f, *rt, demo);
            // Drain whatever else is queued before doing housekeeping.
            for (int i = 0; i < 64 && d.receive(f, 0); ++i) processFrame(f, *rt, demo);
        } else if (!d.running()) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }

        const uint32_t now = millis();
        app::status.canBeat.beat(now);
        if (demo && dash::msElapsed(now, lastDemo, 20)) {
            lastDemo = now;
            updateDemo(*rt, now);
        }
        if (dash::msElapsed(now, lastTick, 100)) {
            lastTick = now;
            if (xSemaphoreTake(app::statsMutex, pdMS_TO_TICKS(5)) == pdTRUE) {
                app::frameStats.tick(now);
                xSemaphoreGive(app::statsMutex);
            }
            if (!d.running() && retry.failing()) {
                if (retry.restartDue(now)) {
                    restartForCan(now);
                } else if (retry.attemptDue(now)) {
                    startBus(d, bc, /*allowAuto=*/true);
                }
            }
            watchdog(d, bc, now);
            if (d.running()) {
                const CanDriver::Counters c = d.counters();
                bc.minute.sample(now, c.rxFrames, c.busErrors);
                publishMinute(bc.minute);
            }
        }
    }
}

}  // namespace

void startCan() {
    xTaskCreatePinnedToCore(canTask, "can", 8192, nullptr, kCanPriority, nullptr, kCanCore);
}

CanDriver::Counters canCounters() {
    return driver ? driver->counters() : CanDriver::Counters{};
}

CanDriver::ErrorState canErrorState() {
    return driver ? driver->errorState() : CanDriver::ErrorState::Active;
}

CanDiagnostics canDiagnostics() {
    CanDiagnostics out;
    if (driver == nullptr || !driver->running()) return out;
    out.running = driver->errorCounters(out.tec, out.rec);
    out.timing = twai_diag::bitTiming();
    return out;
}

std::string canErrorCodesText(const char* indent, size_t maxLines) {
    return driver ? driver->errorCodes().codesText(indent, maxLines) : std::string();
}

void canClearErrorCodes() {
    if (driver) driver->clearErrorCodes();
}

void canFailStarts(uint32_t n) { storeFailStarts(n < kMaxFailStarts ? n : kMaxFailStarts); }

void canSetTiming(uint16_t samplePermille, uint8_t sjw) {
    timingSamplePermille.store(samplePermille);
    timingSjw.store(sjw);
    app::requests.canRestart.store(true);
}

}  // namespace tasks
