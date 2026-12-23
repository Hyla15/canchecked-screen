#include "sim_engine.h"

#include <Arduino.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "dashcore/ms_time.h"
#include "generated/sim_ecus.h"
// ECUs from DBC files that may not be in the repository, for a bench test only:
// `node tools/make_sim_ecus.mjs --local <dbc>...` writes this file; git ignores it.
#if __has_include("generated/sim_ecus_local.h")
#include "generated/sim_ecus_local.h"
#define SIM_LOCAL_ECUS 1
#endif

namespace sim {

using dash::Channel;
using dash::sim::Scenario;
using dash::sim::SignalKind;
using dash::sim::SimEcu;
using dash::sim::SimMessage;
using dash::sim::SimSignal;

namespace {

// The ECUs the simulator can play: those of the repository, then the local ones.
size_t ecuCount() {
#ifdef SIM_LOCAL_ECUS
    return sim_ecus::kEcuCount + sim_ecus_local::kEcuCount;
#else
    return sim_ecus::kEcuCount;
#endif
}

const SimEcu& ecuAt(size_t i) {
#ifdef SIM_LOCAL_ECUS
    if (i >= sim_ecus::kEcuCount) return sim_ecus_local::kEcus[i - sim_ecus::kEcuCount];
#endif
    return sim_ecus::kEcus[i];
}

std::string format(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char* fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return buf;
}

// Whether a GPIO of the classic ESP32 can carry CAN TX or the LED (`output`), or CAN RX.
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
constexpr uint16_t kNoisePeriodMs = 200;  // 5 Hz per noise ID
constexpr size_t kNoiseIds = 3;
// Candidates for IDs that are not in the DBC: an OBD-II reply, two odd ones, and an
// extended J1939-style ID. The first three that the ECU does not use are sent.
constexpr PackedId kNoiseCandidates[] = {PackedId::of(0x7E8, false), PackedId::of(0x123, false),
                                         PackedId::of(0x5A5, false), PackedId::of(0x0F1, false),
                                         PackedId::of(0x18DAF110, true)};

bool parseId(const char* text, uint32_t& id) {
    if (text == nullptr || *text == '\0') return false;
    char* end = nullptr;
    const unsigned long v = strtoul(text, &end, 0);
    if (end == nullptr || *end != '\0' || v >= (1ul << 29)) return false;
    id = uint32_t(v);
    return true;
}

PackedId idOf(const SimMessage& m) { return PackedId::of(m.id, m.ext); }

std::string idText(PackedId id) {
    return id.ext() ? format("0x%08lX", (unsigned long)id.id()) : format("0x%03lX", (unsigned long)id.id());
}

// "a, b, c": the names nameOf() gives for 0 to count - 1.
template <typename NameOf>
std::string listOf(size_t count, NameOf nameOf) {
    std::string out;
    for (size_t i = 0; i < count; ++i) {
        if (i) out += ", ";
        out += nameOf(i);
    }
    return out;
}

}  // namespace

void Engine::begin(const Settings& s, uint32_t nowMs) {
    std::lock_guard<std::mutex> lock(mu_);
    settings_ = s;
    std::string why;
    if (settings_.ecu >= ecuCount()) settings_.ecu = 0;
    if (settings_.scenario >= dash::sim::kScenarioCount) settings_.scenario = uint8_t(Scenario::Drive);
    if (settings_.skipCount > Settings::kMaxSkip) settings_.skipCount = 0;
    if (!pinUsable(settings_.txPin, true, why) || !pinUsable(settings_.rxPin, false, why) ||
        settings_.txPin == settings_.rxPin) {
        settings_.txPin = Settings{}.txPin;
        settings_.rxPin = Settings{}.rxPin;
    }
    scenario_ = Scenario(settings_.scenario);
    for (double& f : fixed_) f = NAN;
    scenarioStartMs_ = nowMs;
    rateSinceMs_ = nowMs;
    useEcuLocked(settings_.ecu, nowMs);
    startCanLocked();
}

void Engine::startCanLocked() {
    can_.stop();
    canProblem_.clear();
    if (!settings_.running) return;
    if (!can_.start(settings_.txPin, settings_.rxPin, settings_.bitrate, !settings_.needAck, settings_.resend)) {
        canProblem_ = "the TWAI controller did not start (see the log above)";
    }
}

void Engine::useEcuLocked(uint8_t index, uint32_t nowMs) {
    ecu_ = &ecuAt(index);
    builder_.setEcu(ecu_);
    periods_.assign(ecu_->messageCount, 0);
    for (uint16_t i = 0; i < ecu_->messageCount; ++i) periods_[i] = ecu_->messages[i].periodMs;
    schedule_.reset(periods_, nowMs);
    updateSkipLocked();

    noiseIds_.clear();
    for (const PackedId cand : kNoiseCandidates) {
        if (noiseIds_.size() == kNoiseIds) break;
        bool used = false;
        for (uint16_t i = 0; i < ecu_->messageCount; ++i) used = used || idOf(ecu_->messages[i]) == cand;
        if (!used) noiseIds_.push_back(cand);
    }
    noiseSchedule_.reset(std::vector<uint16_t>(noiseIds_.size(), kNoisePeriodMs), nowMs);
}

void Engine::updateSkipLocked() {
    skipped_.assign(ecu_->messageCount, false);
    for (uint8_t k = 0; k < settings_.skipCount; ++k) {
        for (uint16_t i = 0; i < ecu_->messageCount; ++i) {
            if (idOf(ecu_->messages[i]) == settings_.skip[k]) skipped_[i] = true;
        }
    }
}

void Engine::tick(uint32_t nowMs) {
    std::lock_guard<std::mutex> lock(mu_);
    can_.poll(nowMs);
    if (dash::msElapsed(nowMs, rateSinceMs_, 1000)) {
        const SimCan::Counters c = can_.counters();
        framesPerSecond_ = c.sent - rateSent_;
        ackErrorsPerSecond_ = c.ackErrors - rateAckErrors_;
        busErrorsPerSecond_ = c.busErrors - rateBusErrors_;
        rateSent_ = c.sent;
        rateAckErrors_ = c.ackErrors;
        rateBusErrors_ = c.busErrors;
        rateSinceMs_ = nowMs;
        minuteFailed_.sample(nowMs, c.sent, c.failed);
        minuteErrors_.sample(nowMs, c.sent, c.busErrors);
    }
    if (!settings_.running || !can_.running() || ecu_ == nullptr) return;

    const uint32_t t = dash::msAge(nowMs, scenarioStartMs_);
    const int dropped = dash::sim::droppedMessage(scenario_, t, ecu_->messageCount);
    double values[dash::kChannelCount];
    bool haveValues = false;
    for (int i; (i = schedule_.nextDue(nowMs)) >= 0;) {
        if (skipped_[size_t(i)] || i == dropped) continue;
        if (!haveValues) {
            dash::sim::scenarioValues(scenario_, t, fixed_, values);
            haveValues = true;
        }
        dash::CanFrame f;
        builder_.build(size_t(i), t, values, scenario_ == Scenario::Flags, f);
        can_.send(f);
    }
    sendCrowdLocked(nowMs);
    if (!settings_.noise) return;
    for (int i; (i = noiseSchedule_.nextDue(nowMs)) >= 0;) {
        dash::CanFrame f;
        f.extended = noiseIds_[size_t(i)].ext();
        f.id = noiseIds_[size_t(i)].id();
        f.dlc = 8;
        const uint32_t n = noiseCount_++;
        f.data[0] = uint8_t(n);
        f.data[1] = uint8_t(n >> 8);
        for (uint8_t b = 2; b < 8; ++b) f.data[b] = uint8_t(0xA0 + b * 0x11 + i);
        can_.send(f);
    }
}

// Each frame counts up in its first four bytes, so whoever receives them can see which ones are missing.
void Engine::sendCrowdLocked(uint32_t nowMs) {
    if (crowd_.empty()) return;
    crowdDue_ = std::min<uint32_t>(crowdDue_ + dash::msAge(nowMs, crowdMs_) * crowdPerSecond_, 16000);
    crowdMs_ = nowMs;
    for (; crowdDue_ >= 1000; crowdDue_ -= 1000) {
        const PackedId id = crowd_[crowdCount_ % crowd_.size()];
        dash::CanFrame f;
        f.extended = id.ext();
        f.id = id.id();
        f.dlc = 8;
        for (uint8_t b = 0; b < 4; ++b) f.data[b] = uint8_t(crowdCount_ >> (8 * b));
        for (uint8_t b = 4; b < 8; ++b) f.data[b] = uint8_t(crowdCount_ * (b * 37u) >> 3);
        if (!can_.send(f)) return;
        ++crowdCount_;
    }
}

bool Engine::setCrowd(uint32_t ids, uint32_t perSecond, std::string& why) {
    if (ids > 600 || perSecond > 16000 || (ids > 0 && perSecond == 0)) {
        why = "crowd takes at most 600 IDs and 1 to 16000 frames a second";
        return false;
    }
    std::lock_guard<std::mutex> lock(mu_);
    crowd_.clear();
    for (uint32_t k = 0; crowd_.size() < ids; ++k) {
        const PackedId id = k % 3 == 2 ? PackedId::of(0x18DA0000u + k * 0x101u, true) : PackedId::of((0x011u + k * 3u) & 0x7FFu, false);
        bool used = std::find(crowd_.begin(), crowd_.end(), id) != crowd_.end();
        for (uint16_t i = 0; i < ecu_->messageCount; ++i) used = used || idOf(ecu_->messages[i]) == id;
        if (!used) crowd_.push_back(id);
    }
    crowdPerSecond_ = perSecond;
    crowdDue_ = 0;
    crowdMs_ = millis();
    return true;
}

bool Engine::setEcu(const char* id, std::string& why) {
    for (size_t i = 0; i < ecuCount(); ++i) {
        if (strcasecmp(id, ecuAt(i).id) != 0) continue;
        std::lock_guard<std::mutex> lock(mu_);
        settings_.ecu = uint8_t(i);
        useEcuLocked(settings_.ecu, millis());
        saveSettings(settings_);
        return true;
    }
    why = "unknown ECU '" + std::string(id) + "' (" + ecuList() + ")";
    return false;
}

bool Engine::setScenario(const char* name, std::string& why) {
    Scenario s = Scenario::Drive;
    if (!dash::sim::scenarioFromName(name, s)) {
        why = "unknown scenario '" + std::string(name ? name : "") + "' (" + scenarioList() + ")";
        return false;
    }
    std::lock_guard<std::mutex> lock(mu_);
    startScenarioLocked(s);
    return true;
}

void Engine::startScenarioLocked(Scenario s) {
    scenario_ = s;
    scenarioStartMs_ = millis();
    settings_.scenario = uint8_t(s);
    saveSettings(settings_);
}

const char* Engine::nextScenario() {
    std::lock_guard<std::mutex> lock(mu_);
    startScenarioLocked(Scenario((size_t(scenario_) + 1) % dash::sim::kScenarioCount));
    return dash::sim::scenarioName(scenario_);
}

bool Engine::setFixed(const char* channel, const char* value, std::string& why) {
    std::lock_guard<std::mutex> lock(mu_);
    if (strcasecmp(channel, "off") == 0 || strcasecmp(channel, "none") == 0) {
        for (double& f : fixed_) f = NAN;
        return true;
    }
    Channel ch = Channel::Count;
    if (!dash::channelFromId(channel, ch)) {
        why = "unknown channel '" + std::string(channel) + "' (" +
              listOf(dash::kChannelCount, [](size_t c) { return dash::channelInfo(Channel(c)).id; }) + ")";
        return false;
    }
    double v = NAN;
    if (value == nullptr) {
        why = "give a value, or 'off'";
        return false;
    }
    if (strcasecmp(value, "off") != 0) {
        char* end = nullptr;
        v = strtod(value, &end);
        if (end == nullptr || *end != '\0' || !std::isfinite(v)) {
            why = "'" + std::string(value) + "' is not a number";
            return false;
        }
    }
    fixed_[size_t(ch)] = v;
    if (scenario_ != Scenario::Fixed) startScenarioLocked(Scenario::Fixed);
    return true;
}

int Engine::findMessageLocked(const char* text, std::string& why) const {
    uint32_t id = 0;
    if (!parseId(text, id)) {
        why = "'" + std::string(text ? text : "") + "' is not a CAN ID (such as 0x305 or 773)";
        return -1;
    }
    for (const bool ext : {false, true}) {  // a standard ID first, then an extended one
        for (uint16_t i = 0; i < ecu_->messageCount; ++i) {
            if (idOf(ecu_->messages[i]) == PackedId::of(id, ext)) return i;
        }
    }
    why = idText(PackedId::of(id, id > 0x7FF)) + " is not a message of " + ecu_->name + " ('rate' lists them)";
    return -1;
}

bool Engine::setRate(const char* id, const char* hz, std::string& why) {
    std::lock_guard<std::mutex> lock(mu_);
    const int i = findMessageLocked(id, why);
    if (i < 0) return false;
    uint16_t period = 0;
    if (hz != nullptr && strcasecmp(hz, "default") == 0) {
        period = ecu_->messages[i].periodMs;
    } else {
        char* end = nullptr;
        const double f = hz ? strtod(hz, &end) : NAN;
        if (hz == nullptr || end == nullptr || *end != '\0' || !(f >= 0 && f <= 1000)) {
            why = "the rate is 0 to 1000 (Hz; 0 = not sent), or 'default'";
            return false;
        }
        if (f > 0) period = uint16_t(std::lround(std::fmin(std::fmax(1000.0 / f, 1.0), 65535.0)));
    }
    periods_[size_t(i)] = period;
    schedule_.setPeriod(size_t(i), period, millis());
    return true;
}

bool Engine::skip(const char* text, std::string& why) {
    std::lock_guard<std::mutex> lock(mu_);
    if (strcasecmp(text, "none") == 0) {
        settings_.skipCount = 0;
    } else {
        const int i = findMessageLocked(text, why);
        if (i < 0) return false;
        if (skipped_[size_t(i)]) return true;  // already left out
        if (settings_.skipCount >= Settings::kMaxSkip) {
            why = format("at most %u messages can be left out", unsigned(Settings::kMaxSkip));
            return false;
        }
        settings_.skip[settings_.skipCount++] = idOf(ecu_->messages[i]);
    }
    updateSkipLocked();
    saveSettings(settings_);
    return true;
}

void Engine::setNoise(bool on) {
    std::lock_guard<std::mutex> lock(mu_);
    if (on && !settings_.noise) {
        noiseSchedule_.reset(std::vector<uint16_t>(noiseIds_.size(), kNoisePeriodMs), millis());
    }
    settings_.noise = on;
    saveSettings(settings_);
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

void Engine::setNeedAck(bool on) {
    std::lock_guard<std::mutex> lock(mu_);
    settings_.needAck = on;
    startCanLocked();
    saveSettings(settings_);
}

void Engine::setResend(bool on) {
    std::lock_guard<std::mutex> lock(mu_);
    settings_.resend = on;
    startCanLocked();
    saveSettings(settings_);
}

bool Engine::jam(uint32_t ms, std::string& why) {
    if (ms == 0 || ms > 5000) {
        why = "jam takes 1 to 5000 ms";
        return false;
    }
    std::lock_guard<std::mutex> lock(mu_);
    can_.stop();
    const int tx = settings_.txPin;
    pinMode(tx, OUTPUT);
    for (const uint32_t t0 = millis(); !dash::msElapsed(millis(), t0, ms);) {
        digitalWrite(tx, LOW);  // dominant
        delayMicroseconds(1 + esp_random() % 60);
        digitalWrite(tx, HIGH);
        delayMicroseconds(1 + esp_random() % 120);
    }
    startCanLocked();
    return true;
}

bool Engine::setPins(int tx, int rx, std::string& why) {
    if (!pinUsable(tx, true, why) || !pinUsable(rx, false, why)) return false;
    std::lock_guard<std::mutex> lock(mu_);
    if (tx == rx || tx == settings_.ledPin || rx == settings_.ledPin) {
        why = tx == rx ? "TX and RX need two different pins" : "that pin is the LED's ('led off' first)";
        return false;
    }
    settings_.txPin = int8_t(tx);
    settings_.rxPin = int8_t(rx);
    startCanLocked();
    saveSettings(settings_);
    return true;
}

bool Engine::setLedPin(int pin, std::string& why) {
    if (pin >= 0 && pin != 2 && !pinUsable(pin, true, why)) return false;  // GPIO2: the usual LED
    std::lock_guard<std::mutex> lock(mu_);
    if (pin >= 0 && (pin == settings_.txPin || pin == settings_.rxPin)) {
        why = format("GPIO%d is a CAN pin", pin);
        return false;
    }
    settings_.ledPin = int8_t(pin < 0 ? -1 : pin);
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

Engine::Led Engine::led(uint32_t nowMs) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!settings_.running || !can_.running()) return Led::Off;
    if (busErrorsPerSecond_ > 0 || can_.state() != SimCan::State::Active) return Led::On;
    return dash::msElapsed(nowMs, can_.lastTxMs(), 500) ? Led::Off : Led::Blink;
}

int Engine::ledPin() {
    std::lock_guard<std::mutex> lock(mu_);
    return settings_.ledPin;
}

double Engine::busLoadLocked() const {
    if (ecu_ == nullptr) return 0;
    double load = 0;
    for (uint16_t i = 0; i < ecu_->messageCount; ++i) {
        const SimMessage& m = ecu_->messages[i];
        const uint16_t period = schedule_.period(i);
        if (period == 0 || skipped_[i]) continue;
        load += dash::sim::busShare(1000.0 / period, dash::sim::frameBitsWorstCase(m.ext, m.dlc), settings_.bitrate);
    }
    if (settings_.noise) {
        for (const PackedId id : noiseIds_) {
            load += dash::sim::busShare(1000.0 / kNoisePeriodMs, dash::sim::frameBitsWorstCase(id.ext(), 8),
                                        settings_.bitrate);
        }
    }
    return load;
}

std::string Engine::ecuList() {
    return listOf(ecuCount(), [](size_t i) { return ecuAt(i).id; });
}

std::string Engine::scenarioList() {
    return listOf(dash::sim::kScenarioCount, [](size_t i) { return dash::sim::scenarioName(Scenario(i)); });
}

std::string Engine::statusText() {
    std::lock_guard<std::mutex> lock(mu_);
    const uint32_t now = millis();
    std::string out;
    int channels = 0;
    for (uint16_t i = 0; i < ecu_->signalCount; ++i) {
        if (ecu_->signals[i].kind == SignalKind::Channel) ++channels;
    }
    out += format("ECU:      %s (%s, from %s): %u messages, %d channels\n", ecu_->id, ecu_->name, ecu_->dbc,
                  unsigned(ecu_->messageCount), channels);
    out += format("Scenario: %s, for %lu s", dash::sim::scenarioName(scenario_),
                  (unsigned long)(dash::msAge(now, scenarioStartMs_) / 1000));
    if (scenario_ == Scenario::Fixed) {
        std::string set;
        for (size_t c = 0; c < dash::kChannelCount; ++c) {
            if (std::isnan(fixed_[c])) continue;
            set += format("%s%s %g", set.empty() ? "" : ", ", dash::channelInfo(Channel(c)).id, fixed_[c]);
        }
        out += " (" + (set.empty() ? std::string("nothing set: idle values") : set) + ")";
    }
    out += "\n";
    out += format("CAN:      %lu kbit/s, TX GPIO%d, RX GPIO%d, %s%s\n", (unsigned long)(settings_.bitrate / 1000),
                  settings_.txPin, settings_.rxPin,
                  settings_.needAck ? "normal mode (frames need the dashboard's ACK)"
                                    : "self-test mode (frames need no ACK; 'ack on' to need one)",
                  settings_.resend ? ", failed frames go out again" : "");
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
    const dash::MinuteRate::Window failed = minuteFailed_.window();
    const dash::MinuteRate::Window errors = minuteErrors_.window();
    out += format("          last %lu s: %lu sent, %lu failed (%.3f %%), %lu bus errors\n",
                  (unsigned long)(failed.ms / 1000), (unsigned long)failed.frames, (unsigned long)failed.errors,
                  failed.percent(), (unsigned long)errors.errors);
    uint16_t tec = 0, rec = 0;
    const bool counters = can_.errorCounters(tec, rec);
    out += format("Bus:      %s", stateName(can_.state()));
    if (counters) out += format(" (TEC %u, REC %u)", unsigned(tec), unsigned(rec));
    out += format("; errors %lu (%s); bus-off %lu times\n", (unsigned long)c.busErrors,
                  dash::busErrorKindsText(c.kinds).c_str(), (unsigned long)c.busOffs);
    if (can_.running()) out += "Timing:   " + can_.bitTiming().text() + "\n";
    if (ackErrorsPerSecond_ > 0 && settings_.running) {
        out += "          ACK errors now: no node acknowledges. Is the dashboard on the bus, at this bitrate?\n";
    }

    std::string faults;
    for (uint8_t k = 0; k < settings_.skipCount; ++k) {
        faults += (faults.empty() ? "skip " : ", ") + idText(settings_.skip[k]);
    }
    for (uint16_t i = 0; i < ecu_->messageCount; ++i) {
        if (periods_[i] == ecu_->messages[i].periodMs) continue;
        faults += (faults.empty() ? "" : "; ") + std::string("rate ") + idText(idOf(ecu_->messages[i]));
        faults += periods_[i] ? format(" every %u ms", unsigned(periods_[i])) : std::string(" off");
    }
    if (!crowd_.empty()) faults += format("%scrowd of %u IDs, %lu frames/s", faults.empty() ? "" : "; ", unsigned(crowd_.size()), (unsigned long)crowdPerSecond_);
    if (settings_.noise) {
        faults += faults.empty() ? "noise on (" : "; noise on (";
        for (size_t k = 0; k < noiseIds_.size(); ++k) {
            faults += (k ? ", " : "") + idText(noiseIds_[k]);
        }
        faults += ")";
    }
    out += "Faults:   " + (faults.empty() ? std::string("none") : faults) + "\n";
    out += settings_.ledPin >= 0 ? format("LED:      GPIO%d\n", settings_.ledPin) : std::string("LED:      off\n");
    return out;
}

std::string Engine::errorsText() {
    const std::string codes = can_.errorCodes().codesText("  ", 0);
    return codes.empty() ? "No bus errors since the start or 'errors clear'.\n"
                         : "Bus errors by code (count, code, kind, sending or receiving, where):\n" + codes;
}

void Engine::clearErrors() { can_.clearErrorCodes(); }

std::string Engine::valuesText() {
    std::lock_guard<std::mutex> lock(mu_);
    const uint32_t t = dash::msAge(millis(), scenarioStartMs_);
    double values[dash::kChannelCount];
    dash::sim::scenarioValues(scenario_, t, fixed_, values);
    const int dropped = dash::sim::droppedMessage(scenario_, t, ecu_->messageCount);
    std::string out = format("Scenario %s at %lu s; values in the dashboard's units:\n", dash::sim::scenarioName(scenario_),
                             (unsigned long)(t / 1000));
    for (size_t c = 0; c < dash::kChannelCount; ++c) {
        const dash::ChannelInfo& info = dash::channelInfo(Channel(c));
        const SimMessage* m = nullptr;
        const SimSignal* s = dash::sim::channelSignal(*ecu_, Channel(c), &m);
        if (s == nullptr) {
            out += format("  %-16s %-14s (%s does not send it)\n", info.id, "--", ecu_->name);
            continue;
        }
        std::string value;
        if (s->flagBits != 0 && scenario_ == Scenario::Flags) {
            value = format("0x%llX", (unsigned long long)dash::sim::flagPattern(s->flagBits, t));
        } else {
            value = format("%.*f %s", int(info.decimals) + 1, values[c], info.unit);
        }
        const size_t index = size_t(m - ecu_->messages);
        const char* note = skipped_[index] ? " (skipped)" : int(index) == dropped ? " (dropped now)" :
                           periods_[index] == 0 ? " (rate 0: not sent)" : "";
        out += format("  %-16s %-14s %s in %s %s%s\n", info.id, value.c_str(), s->name,
                      idText(idOf(*m)).c_str(), m->name, note);
    }
    return out;
}

std::string Engine::ratesText() {
    std::lock_guard<std::mutex> lock(mu_);
    std::string out = format("Messages of %s:\n", ecu_->name);
    for (uint16_t i = 0; i < ecu_->messageCount; ++i) {
        const SimMessage& m = ecu_->messages[i];
        const std::string rate = periods_[i] ? format("%g Hz", 1000.0 / periods_[i]) : std::string("off");
        out += format("  %-11s %-20s %-9s %s%s\n", idText(idOf(m)).c_str(), m.name, rate.c_str(),
                      periods_[i] != m.periodMs ? "(changed) " : "", skipped_[i] ? "(skipped)" : "");
    }
    return out;
}

}  // namespace sim
