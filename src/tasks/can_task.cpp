// CAN task: owns the TWAI driver, decodes frames into the value table with the decode
// table of the active profile, keeps per-ID statistics and guards the bus against a wrong
// bitrate and a bad contact (dash::BusGuard). As the only writer of the value table it also puts the
// values there that do not come from the CAN bus (dash::OwnValueFeed), whether CAN works or not.

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_system.h>

#include <atomic>
#include <cmath>
#include <memory>

#include "app/app_state.h"
#include "app/logs.h"
#include "app/runtime.h"
#include "can/bitrate_detect.h"
#include "can/can_driver.h"
#include "dashcore/bus_company.h"
#include "dashcore/bus_errors.h"
#include "dashcore/bus_guard.h"
#include "dashcore/can_retry.h"
#include "dashcore/held_up.h"
#include "dashcore/ms_time.h"
#include "dashcore/repeat_filter.h"
#include "dashcore/rtc_count.h"
#include "ota/ota.h"
#include "tasks.h"
#include "watchdog.h"
#include "twai_diag.h"

namespace tasks {
namespace {

using RuntimePtr = std::shared_ptr<const app::Runtime>;

// While only errors come in, at every bitrate, the bitrate is looked for this often.
constexpr uint32_t kRedetectIntervalMs = 1000;

CanDriver* driver = nullptr;

// A controller that does not start is tried again (dash::CanRetry); the last resort is a board
// restart. This word in RTC memory (kept across a software restart, not across a power cycle)
// says the last restart was one for CAN and CAN has not worked since: the next one then waits
// 10 minutes, so the board never restarts in a loop.
constexpr uint32_t kRestartedForCan = 0xCA2B007Du;
RTC_NOINIT_ATTR uint32_t rtcCanRestart;
dash::CanRetry retry;

// The console's `test canfail <n>`: starts that fail on purpose. Kept in RTC memory too, so
// the test goes on after a restart for CAN and shows the 10-minute limit; a power cycle or any
// other reset clears it.
RTC_NOINIT_ATTR dash::RtcCount rtcFailStarts;
std::atomic<uint32_t> failStarts{0};

void storeFailStarts(uint32_t n) {
    failStarts.store(n);
    rtcFailStarts.set(n);
}

bool demo = false;  // made-up values instead of real ones
dash::OwnValueFeed ownValues;
dash::RepeatFilter repeats;

// What came in, for who else is on the bus and for what the screen says about it. The counts go on for ever.
struct Heard {
    uint32_t fresh = 0, repeated = 0;  // frames: new ones, and the same one again
    bool low = false, high = false;    // how the line was since the last look
    bool unused = false;               // frames that only the bitrate detection saw
    uint32_t errorMs = 0;              // the last look with errors
    bool quiet = false;                // none for a second
    bool others = false;               // somebody else acknowledges while the dashboard only listens
    bool byChoice = false;             // it never acknowledges, so that frames are repeated is no trouble
} heard;

// How the bus's line is at a moment that no frame came.
void lookAtLine(dash::BusGuard* guard) {
    const bool low = driver->lineLow();
    (low ? heard.low : heard.high) = true;
    if (guard != nullptr) guard->line(low);
}

// Every 100 ms, also while the bitrate is looked for: whether trouble on the bus keeps the values away.
void lookWhatIsHeldUp(uint32_t now) {
    static dash::HeldUp heldUp;
    static uint32_t lastMs = 0, fresh = 0, repeated = 0, errors = 0;
    if (!dash::msElapsed(now, lastMs, 100)) return;
    lastMs = now;
    dash::HeldUp::Seen s;
    s.fresh = heard.fresh - fresh;
    s.repeats = heard.byChoice ? 0 : heard.repeated - repeated;
    const uint32_t all = driver->running() ? driver->counters().busErrors : 0;
    s.errors = all < errors ? all : all - errors;  // they begin at 0 again with every start of the controller
    s.moves = heard.unused || (heard.low && heard.high);
    fresh = heard.fresh;
    repeated = heard.repeated;
    errors = all;
    heard.low = heard.high = heard.unused = false;
    if (s.errors > 0) heard.errorMs = now;
    heard.quiet = dash::msElapsed(now, heard.errorMs, 1000);
    heldUp.look(now, s, heard.others);
    app::status.canExcuse.store(uint8_t(heldUp.excuse()));
    app::status.canHeldUp.store(heldUp.say());
}

// The G-forces and the differences. Also called while the bitrate is looked for.
void updateOwnValues() {
    dash::MotionReading motion;
    if (app::motion.take(motion) && !demo) ownValues.put(app::values, motion);
    ownValues.update(app::values, millis(), app::kStaleAfterMs);
}

uint32_t ownGeneration = 0;  // the profile whose places `ownValues` writes to

void configureOwnValues(const app::Runtime& rt) {
    ownValues.configure(rt.profile.catalog);
    ownGeneration = rt.profileGeneration;
}

// The same, and the rest of what this task has to do meanwhile. Once another profile was chosen its places are of other values, for the
// display too: then nothing until this task takes that profile, right after the detection.
void whileDetecting() {
    watchdog::feed();
    app::status.canBeat.beat(millis());
    lookAtLine(nullptr);
    heard.unused = heard.unused || driver->counters().rxFrames > 0;
    lookWhatIsHeldUp(millis());
    if (const auto rt = app::runtime(); rt && rt->profileGeneration == ownGeneration) updateOwnValues();
}

struct BusControl {
    explicit BusControl(const dash::ProfileMeta& profile)
        : bitrate(profile.bitrate), autoBitrate(profile.autoBitrate), rate(profile.bitrate), tryFirst(profile.bitrate),
          guard(/*acknowledges=*/!app::getConfig().can.listenOnly) {}

    uint32_t bitrate;               // from the active profile
    bool autoBitrate;
    uint32_t rate;                  // in use: the profile's, or the one that was detected
    // The detection (bitrate::detect): the bitrate it tries first, which place it is at, and how many times in a row
    // it heard only errors.
    uint32_t tryFirst;
    size_t tryAt = 0;
    uint32_t failedDetections = 0;
    dash::BusGuard guard;           // when to acknowledge, when to listen only
    dash::BusCompany company;       // who else does
    uint32_t windowFresh = 0;       // of `heard`
    uint32_t windowRepeated = 0;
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

void publishRunning(const CanDriver& d, const dash::BusGuard& guard) {
    app::status.bitrate.store(d.bitrate());
    app::status.listenOnly.store(d.listenOnly());
    app::status.canWaitS.store((guard.waitLeftMs(millis()) + 999) / 1000);
    app::status.canAlone.store(guard.alone());
    setState(guard.trouble() || guard.pausing() ? app::CanState::Errors
             : d.listenOnly() ? app::CanState::ListenOnly
                              : app::CanState::Running);
}

void startFailed(const CanConfig& cfg, esp_err_t err) {
    const uint32_t now = millis();
    retry.failed(now);
    app::status.canStartFailures.fetch_add(1);
    setState(app::CanState::Failed);
    if (retry.worthALine()) {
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
void restartForCan() {
    if (ota::uploading() || app::requests.restartAtMs.load() != 0) return;
    app::logf("[can] the CAN controller has not started for %lu s: restarting the dashboard%s",
              (unsigned long)(retry.restartedForCan() ? dash::CanRetry::kRestartAgainAfterMs / 1000
                                                      : dash::CanRetry::kRestartAfterMs / 1000),
              retry.restartedForCan() ? "" : " (the next restart for CAN waits 10 minutes)");
    rtcCanRestart = kRestartedForCan;
    app::requestRestart(500);
}

void detectBitrate(CanDriver& d, BusControl& bc, const CanConfig& cfg) {
    if (!bc.guard.trouble()) setState(app::CanState::Detecting);
    const bitrate::Result r = bitrate::detect(d, cfg.txPin, cfg.rxPin, bc.tryFirst, bc.tryAt, whileDetecting);
    bc.lastRedetectMs = millis();
    bc.failedDetections = r.found || r.silent ? 0 : bc.failedDetections + 1;
    // A bus with only errors on it is looked at every second or so: not a line for each time.
    const bool say = r.found || (bc.failedDetections > 0 && (bc.failedDetections <= 2 || bc.failedDetections % 20 == 0));
    for (size_t i = 0; say && i < r.probeCount; ++i) {
        if (r.probes[i].bitrate != 0) app::logf("[can] probe %s", bitrate::describe(r.probes[i]).c_str());
    }
    if (r.found) {
        // Clean frames: normal mode is safe (unless the guard has another reason to wait).
        if (!r.noisy) bc.guard.detected(millis(), r.bitrate != bc.rate);
        bc.rate = bc.tryFirst = r.bitrate;
        bc.tryAt = 0;
        app::logf("[can] detected %lu kbit/s%s", (unsigned long)(bc.rate / 1000),
                  r.noisy ? ", with errors between the frames" : "");
    } else if (r.silent) {
        if (r.bitrate != bc.rate) bc.guard.unknown(millis());
        bc.rate = r.bitrate;  // the first error sends it on to the next one (guardBus)
    } else if (say) {
        app::logf("[can] no clean frames at any bitrate; listening at %lu kbit/s", (unsigned long)(bc.rate / 1000));
    }
}

bool startBus(CanDriver& d, BusControl& bc, bool allowAuto) {
    const CanConfig cfg = app::getConfig().can;

    if (failStarts.load() > 0) {
        storeFailStarts(failStarts.load() - 1);
        d.stop();
        app::logf("[can] test: this start fails");
        startFailed(cfg, ESP_FAIL);
        return false;
    }

    if (bc.autoBitrate && allowAuto) detectBitrate(d, bc, cfg);

    heard.byChoice = cfg.listenOnly;
    const bool listenOnly = cfg.listenOnly || bc.guard.listening();
    dash::BitTiming timing;
    const bool ownTiming = timingSamplePermille.load() != 0 &&
                           dash::makeBitTiming(getApbFrequency(), bc.rate, timingSamplePermille.load(), timingSjw.load(), timing);
    if (!d.start(cfg.txPin, cfg.rxPin, bc.rate, listenOnly, ownTiming ? &timing : nullptr)) {
        startFailed(cfg, d.lastError());
        return false;
    }
    startWorked();
    d.resetCounters();
    repeats.reset();
    bc.busOff = false;
    bc.windowStartMs = millis();
    bc.guard.started(bc.windowStartMs);
    bc.windowFrames = 0;
    bc.windowErrors = 0;
    bc.windowFresh = heard.fresh;
    bc.windowRepeated = heard.repeated;
    bc.minute.reset(bc.windowStartMs, 0, 0);
    publishMinute(bc.minute);
    publishRunning(d, bc.guard);
    app::logf("[can] running at %lu kbit/s, %s", (unsigned long)(bc.rate / 1000),
              listenOnly ? "listen-only" : "normal mode (ACK, no transmit)");
    return true;
}

void processFrame(const dash::CanFrame& f, const app::Runtime& rt, bool listenOnly) {
    if (const app::Lock lock{app::statsMutex, pdMS_TO_TICKS(5)}) app::frameStats.record(f);

    // What nobody acknowledges is sent again and again, so it says nothing about now.
    const bool isNew = !listenOnly || repeats.isNew(f, heard.quiet || heard.others);
    ++(isNew ? heard.fresh : heard.repeated);
    if (isNew && !demo) rt.profile.table.decode(f, app::values, f.timestampMs);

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
    for (size_t slot = 0; slot < rt.profile.catalog.fromCan(); ++slot) {
        const dash::CatalogEntry& e = entries[slot];
        float v;
        if (e.source.kind == dash::ValueSource::Kind::Channel) {
            v = demoValue(e.source.channel, t, rpm);
        } else {
            v = 50.0f + 50.0f * sinf(t * 0.5f + float(slot));  // anything that moves
        }
        app::values.set(slot, v, now);
    }
    // Bends to both sides while the car speeds up and brakes; the differences follow from the rest.
    dash::MotionReading g;
    g.atMs = now;
    g.g[size_t(dash::Motion::Lateral)] = 0.9f * sinf(t * 2.0f * float(M_PI) / 7.0f);
    g.g[size_t(dash::Motion::Longitudinal)] = 0.6f * sinf(t * 2.0f * float(M_PI) / 5.0f);
    g.g[size_t(dash::Motion::Total)] = hypotf(g.g[size_t(dash::Motion::Lateral)], g.g[size_t(dash::Motion::Longitudinal)]);
    ownValues.put(app::values, g);
}

// What the guard decided, for the log.
void logGuard(const dash::BusGuard& guard, dash::BusGuard::Change change, uint32_t now, uint32_t rate, uint32_t frames,
              uint32_t errors) {
    const unsigned long kbps = rate / 1000;
    const unsigned long wait = guard.waitLeftMs(now) / 1000;  // 0: it only listens anyway, by choice
    switch (change) {
        case dash::BusGuard::Change::Trouble:
            if (guard.reason() == dash::BusGuard::Reason::NoFrames) {
                if (errors > 0) app::logf("[can] %lu bus errors and no valid frame at %lu kbit/s: wrong bitrate or wiring", (unsigned long)errors, kbps);
                else app::logf("[can] the bus is busy, but no valid frame at %lu kbit/s: wrong bitrate or wiring", kbps);
                app::logf("[can] the bitrate can be set with 'bitrate <125|250|500|1000>'");
            } else {
                app::logf("[can] too many bus errors between the good frames (%lu errors, %lu good frames within a second): a bad contact?",
                          (unsigned long)errors, (unsigned long)frames);
            }
            if (wait > 0) {
                app::logf("[can] listening only, so as not to disturb the ECU, for at least %lu s", wait);
                logs::mark(dash::LogMark::Kind::Note, "CAN errors: only listening", now);
            }
            break;
        case dash::BusGuard::Change::Pause:
            app::logf("[can] many bus errors at once: listening only until the bus is quiet, so as not to disturb the ECU");
            break;
        case dash::BusGuard::Change::Checked:
            app::logf("[can] clean frames at %lu kbit/s: acknowledging them from now on", kbps);
            break;
        case dash::BusGuard::Change::Back:
            app::logf("[can] clean frames at %lu kbit/s, back to normal mode", kbps);
            logs::mark(dash::LogMark::Kind::Note, "CAN back to normal", now);
            break;
        case dash::BusGuard::Change::None: break;
    }
}

// Once per window: may the frames be acknowledged (dash::BusGuard), is the bus off.
void guardBus(CanDriver& d, BusControl& bc, uint32_t now) {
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

    heard.others = d.listenOnly() && bc.company.who() == dash::BusCompany::Who::Others;
    const CanDriver::Counters c = d.counters();
    bc.guard.harm(d.harm());
    if (d.stoppedItself()) {
        const dash::BusGuard::Change stop = bc.guard.tooMuch(now);
        logGuard(bc.guard, stop, now, d.bitrate(), c.rxFrames - bc.windowFrames, c.busErrors - bc.windowErrors);
        if (stop == dash::BusGuard::Change::Trouble) bc.company.trouble();
        startBus(d, bc, /*allowAuto=*/false);
        return;
    }
    if (bc.autoBitrate && bc.failedDetections == 0 && c.rxFrames == 0 && c.busErrors > 0) {
        // The bus was silent until now, and what comes in is not good at this bitrate.
        ++bc.tryAt;
        startBus(d, bc, /*allowAuto=*/true);
        return;
    }
    dash::BusGuard::Change change = bc.guard.look(now, c.rxFrames, c.busErrors);
    if (change == dash::BusGuard::Change::Checked) {  // the end of a pause
        logGuard(bc.guard, change, now, d.bitrate(), 0, 0);
        startBus(d, bc, /*allowAuto=*/false);
        return;
    }
    const bool deaf = change == dash::BusGuard::Change::Trouble;
    if (!deaf && !dash::msElapsed(now, bc.windowStartMs, dash::BusGuard::kWindowMs)) return;
    const uint32_t frames = c.rxFrames - bc.windowFrames;
    const uint32_t errors = c.busErrors - bc.windowErrors;
    bc.windowFrames = c.rxFrames;
    bc.windowErrors = c.busErrors;
    bc.windowStartMs = now;

    if (d.listenOnly() && !deaf) {
        bc.company.second(d.bitrate(), heard.fresh - bc.windowFresh, heard.repeated - bc.windowRepeated);
        const bool alone = bc.company.who() == dash::BusCompany::Who::Nobody;
        if (alone && bc.guard.trouble() && !bc.guard.alone()) {
            bc.guard.setAlone(true);
            app::logf("[can] nobody else acknowledges the ECU's frames, so no new values come in: listening for %lu s more at most",
                      (unsigned long)(bc.guard.waitLeftMs(now) + 999) / 1000);
        }
        bc.guard.setAlone(alone);
    }
    bc.windowFresh = heard.fresh;
    bc.windowRepeated = heard.repeated;
    if (!deaf) change = bc.guard.window(now, frames, errors);
    if (change == dash::BusGuard::Change::Trouble) bc.company.trouble();
    const bool byChoice = app::getConfig().can.listenOnly;
    if (!byChoice || change == dash::BusGuard::Change::Trouble) {
        logGuard(bc.guard, change, now, d.bitrate(), frames, errors);
    }

    if (bc.autoBitrate && deaf) {
        ++bc.tryAt;  // not at this bitrate any more, so another one first
        startBus(d, bc, /*allowAuto=*/true);
    } else if (d.listenOnly() != (byChoice || bc.guard.listening())) {
        startBus(d, bc, /*allowAuto=*/false);  // "failed" is retried as any start that fails
    } else if (bc.guard.trouble() && frames == 0 && bc.autoBitrate &&
               dash::msElapsed(now, bc.lastRedetectMs, kRedetectIntervalMs)) {
        startBus(d, bc, /*allowAuto=*/true);
    } else {
        publishRunning(d, bc.guard);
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
    storeFailStarts(softRestart && rtcFailStarts.valid() ? rtcFailStarts.count : 0);
    if (failStarts.load() > 0) app::logf("[can] test: %lu more starts fail", (unsigned long)failStarts.load());

    RuntimePtr rt = app::runtime();
    uint32_t gen = app::runtimeGeneration();
    configureOwnValues(*rt);
    BusControl bc(rt->profile.meta);
    watchdog::watchThisTask("CAN");
    startBus(d, bc, /*allowAuto=*/true);

    uint32_t lastTick = 0;
    uint32_t lastDemo = 0;
    dash::CanFrame f;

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
                configureOwnValues(*next);
                const dash::ProfileMeta& m = next->profile.meta;
                if (m.bitrate != bc.bitrate || m.autoBitrate != bc.autoBitrate) restart = true;
            }
            rt = std::move(next);
        }
        if (restart) {
            app::values.clearAll();  // asked for, so what stops coming in meanwhile is not lost
            bc = BusControl(rt->profile.meta);
            startBus(d, bc, /*allowAuto=*/true);
        }

        if (demo != app::requests.demo.load()) {
            demo = !demo;
            app::values.clearAll();  // made-up and real values do not mix
        }
        if (d.running() && d.receive(f, pdMS_TO_TICKS(5))) {
            processFrame(f, *rt, d.listenOnly());
            // Drain whatever else is queued before doing housekeeping.
            for (int i = 0; i < 64 && d.receive(f, 0); ++i) processFrame(f, *rt, d.listenOnly());
        } else if (d.running()) {
            lookAtLine(&bc.guard);
        } else {
            vTaskDelay(pdMS_TO_TICKS(20));
        }

        const uint32_t now = millis();
        app::status.canBeat.beat(now);
        if (demo && dash::msElapsed(now, lastDemo, 20)) {
            lastDemo = now;
            updateDemo(*rt, now);
        }
        updateOwnValues();
        logs::sample(*rt, gen, demo, now);
        if (dash::msElapsed(now, lastTick, 100) || (d.running() && d.stoppedItself())) {
            lastTick = now;
            if (const app::Lock lock{app::statsMutex, pdMS_TO_TICKS(5)}) app::frameStats.tick(now);
            app::values.forgetOld(now);
            if (dash::msElapsed(now, app::status.lastFrameMs.load(), dash::ValueTable::kForgetAfterMs)) app::status.anyFrame.store(false);
            if (!d.running() && retry.failing()) {
                if (retry.restartDue(now)) {
                    restartForCan();
                } else if (retry.attemptDue(now)) {
                    startBus(d, bc, /*allowAuto=*/true);
                }
            }
            lookWhatIsHeldUp(now);
            guardBus(d, bc, now);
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

void canFailStarts(uint32_t n) { storeFailStarts(n); }

void canSetTiming(uint16_t samplePermille, uint8_t sjw) {
    timingSamplePermille.store(samplePermille);
    timingSjw.store(sjw);
    app::requests.canRestart.store(true);
}

}  // namespace tasks
