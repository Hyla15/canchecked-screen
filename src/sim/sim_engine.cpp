#include "sim_engine.h"

#include <Arduino.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "dashcore/ms_time.h"
#include "generated/sim_ecus.h"

namespace sim {

using dash::sim::Scenario;
using dash::sim::SimEcu;
using dash::sim::SimMessage;

namespace {

std::string format(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char* fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return buf;
}

// Whether a GPIO of the classic ESP32 can carry CAN TX (`output`) or RX.
bool pinUsable(int pin, bool output, std::string& why) {
    if (pin == 1 || pin == 3) {
        why = format("GPIO%d is the USB serial port", pin);
    } else if (pin >= 6 && pin <= 11) {
        why = format("GPIO%d is connected to the flash chip", pin);
    } else if (pin == 0 || pin == 2 || pin == 5 || pin == 12 || pin == 15) {
        why = format("GPIO%d is a strapping pin: the transceiver could stop the ESP32 from starting", pin);
    } else if (pin >= 34 && pin <= 39 && pin != 37 && pin != 38) {
        if (!output) return true;
        why = format("GPIO%d can only be an input", pin);
    } else if (pin < 0 || pin > 33 || pin == 20 || pin == 24 || (pin >= 28 && pin <= 31)) {
        why = format("GPIO%d does not exist on the ESP32", pin);
    } else {
        return true;
    }
    return false;
}

constexpr double kBusLoadWarning = 0.70;

}  // namespace

void Engine::begin(const Settings& s, uint32_t nowMs) {
    std::lock_guard<std::mutex> lock(mu_);
    settings_ = s;
    std::string why;
    if (settings_.ecu >= sim_ecus::kEcuCount) settings_.ecu = 0;
    if (!pinUsable(settings_.txPin, true, why) || !pinUsable(settings_.rxPin, false, why) ||
        settings_.txPin == settings_.rxPin) {
        settings_.txPin = Settings{}.txPin;
        settings_.rxPin = Settings{}.rxPin;
    }
    scenarioStartMs_ = nowMs;
    rateSinceMs_ = nowMs;
    useEcuLocked(settings_.ecu, nowMs);
    startCanLocked();
}

void Engine::startCanLocked() {
    can_.stop();
    canProblem_.clear();
    if (!settings_.running) return;
    if (!can_.start(settings_.txPin, settings_.rxPin, settings_.bitrate, false)) {
        canProblem_ = "the TWAI controller did not start (see the log above)";
    }
}

void Engine::useEcuLocked(uint8_t index, uint32_t nowMs) {
    ecu_ = &sim_ecus::kEcus[index];
    builder_.setEcu(ecu_);
    periods_.assign(ecu_->messageCount, 0);
    for (uint16_t i = 0; i < ecu_->messageCount; ++i) periods_[i] = ecu_->messages[i].periodMs;
    schedule_.reset(periods_, nowMs);
}

void Engine::tick(uint32_t nowMs) {
    std::lock_guard<std::mutex> lock(mu_);
    can_.poll(nowMs);
    if (dash::msElapsed(nowMs, rateSinceMs_, 1000)) {
        const SimCan::Counters c = can_.counters();
        framesPerSecond_ = c.sent - rateSent_;
        ackErrorsPerSecond_ = c.ackErrors - rateAckErrors_;
        rateSent_ = c.sent;
        rateAckErrors_ = c.ackErrors;
        rateSinceMs_ = nowMs;
    }
    if (!settings_.running || !can_.running() || ecu_ == nullptr) return;

    const uint32_t t = dash::msAge(nowMs, scenarioStartMs_);
    double values[dash::kChannelCount];
    bool haveValues = false;
    for (int i; (i = schedule_.nextDue(nowMs)) >= 0;) {
        if (!haveValues) {
            dash::sim::scenarioValues(scenario_, t, nullptr, values);
            haveValues = true;
        }
        dash::CanFrame f;
        builder_.build(size_t(i), t, values, scenario_ == Scenario::Flags, f);
        can_.send(f);
    }
}

bool Engine::setEcu(const char* id, std::string& why) {
    for (size_t i = 0; i < sim_ecus::kEcuCount; ++i) {
        if (strcasecmp(id, sim_ecus::kEcus[i].id) != 0) continue;
        std::lock_guard<std::mutex> lock(mu_);
        settings_.ecu = uint8_t(i);
        useEcuLocked(settings_.ecu, millis());
        saveSettings(settings_);
        return true;
    }
    why = "unknown ECU '" + std::string(id) + "': " + ecuList();
    return false;
}

bool Engine::setBitrate(uint32_t bitrate, std::string& why) {
    if (bitrate != 125000 && bitrate != 250000 && bitrate != 500000 && bitrate != 1000000) {
        why = "the bitrate is 125, 250, 500 or 1000 (kbit/s)";
        return false;
    }
    std::lock_guard<std::mutex> lock(mu_);
    settings_.bitrate = bitrate;
    startCanLocked();
    saveSettings(settings_);
    return true;
}

bool Engine::setPins(int tx, int rx, std::string& why) {
    if (!pinUsable(tx, true, why) || !pinUsable(rx, false, why)) return false;
    if (tx == rx) {
        why = "TX and RX need two different pins";
        return false;
    }
    std::lock_guard<std::mutex> lock(mu_);
    settings_.txPin = int8_t(tx);
    settings_.rxPin = int8_t(rx);
    startCanLocked();
    saveSettings(settings_);
    return true;
}

void Engine::setRunning(bool on) {
    std::lock_guard<std::mutex> lock(mu_);
    if (settings_.running == on) return;
    settings_.running = on;
    if (on) {
        startCanLocked();
        schedule_.reset(periods_, millis());
    } else {
        can_.stop();
    }
    saveSettings(settings_);
}

double Engine::busLoadLocked() const {
    if (ecu_ == nullptr) return 0;
    double load = 0;
    for (uint16_t i = 0; i < ecu_->messageCount; ++i) {
        const SimMessage& m = ecu_->messages[i];
        const uint16_t period = schedule_.period(i);
        if (period == 0) continue;
        load += dash::sim::busShare(1000.0 / period, dash::sim::frameBitsWorstCase(m.ext, m.dlc), settings_.bitrate);
    }
    return load;
}

std::string Engine::ecuList() {
    std::string out;
    for (size_t i = 0; i < sim_ecus::kEcuCount; ++i) {
        if (i) out += ", ";
        out += sim_ecus::kEcus[i].id;
    }
    return out;
}

std::string Engine::statusText() {
    std::lock_guard<std::mutex> lock(mu_);
    const uint32_t now = millis();
    std::string out;
    int channels = 0;
    for (uint16_t i = 0; i < ecu_->signalCount; ++i) {
        if (ecu_->signals[i].kind == dash::sim::SignalKind::Channel) ++channels;
    }
    out += format("ECU:      %s (%s, from %s): %u messages, %d channels\n", ecu_->id, ecu_->name, ecu_->dbc,
                  unsigned(ecu_->messageCount), channels);
    out += format("Scenario: %s, for %lu s\n", dash::sim::scenarioName(scenario_),
                  (unsigned long)(dash::msAge(now, scenarioStartMs_) / 1000));
    out += format("CAN:      %lu kbit/s, TX GPIO%d, RX GPIO%d, normal mode (needs the dashboard's ACK)\n",
                  (unsigned long)(settings_.bitrate / 1000), settings_.txPin, settings_.rxPin);
    const double load = busLoadLocked();
    if (!settings_.running) {
        out += "Sending:  no (stopped; 'start' sends again)\n";
    } else if (!canProblem_.empty()) {
        out += "Sending:  no: " + canProblem_ + "\n";
    } else {
        out += format("Sending:  %lu frames/s, bus load up to %.0f %%%s\n", (unsigned long)framesPerSecond_, load * 100,
                      load > kBusLoadWarning ? " (too busy: above 70 % frames come late or get lost)" : "");
    }
    const SimCan::Counters c = can_.counters();
    out += format("Frames:   %lu sent, %lu failed, %lu not queued (queue full)\n", (unsigned long)c.sent,
                  (unsigned long)c.failed, (unsigned long)c.queueFull);
    uint16_t tec = 0, rec = 0;
    const bool counters = can_.errorCounters(tec, rec);
    out += format("Bus:      %s", stateName(can_.state()));
    if (counters) out += format(" (TEC %u, REC %u)", unsigned(tec), unsigned(rec));
    out += format("; errors %lu, of which ACK %lu; bus-off %lu times\n", (unsigned long)c.busErrors,
                  (unsigned long)c.ackErrors, (unsigned long)c.busOffs);
    if (ackErrorsPerSecond_ > 0 && settings_.running) {
        out += "          ACK errors now: no node acknowledges. Is the dashboard on the bus, at this bitrate?\n";
    }
    return out;
}

}  // namespace sim
