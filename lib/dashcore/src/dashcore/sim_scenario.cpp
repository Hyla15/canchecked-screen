#include "sim_scenario.h"

#include <cctype>
#include <cmath>

namespace dash {
namespace sim {
namespace {

const char* const kNames[kScenarioCount] = {"idle",   "sweep", "drive",  "warmup", "alerts",
                                            "flags",  "limits", "dropout", "fixed"};

inline double& at(double* v, Channel c) { return v[size_t(c)]; }

// A warm engine at idle.
void idle(double s, double* v) {
    at(v, Channel::Rpm) = 900 + 25 * std::sin(s * 1.7) + 10 * std::sin(s * 5.3);
    at(v, Channel::Tps) = 1.5 + 0.5 * std::sin(s / 3);
    at(v, Channel::Map) = 35 + 2 * std::sin(s * 1.1);
    at(v, Channel::Clt) = 88 + 0.5 * std::sin(s / 20);
    at(v, Channel::Iat) = 30 + 0.5 * std::sin(s / 15);
    at(v, Channel::Afr) = 14.7 + 0.2 * std::sin(s * 1.3);
    at(v, Channel::Lambda) = at(v, Channel::Afr) / 14.7;
    at(v, Channel::AfrTarget) = 14.7;
    at(v, Channel::LambdaTarget) = 1.0;
    at(v, Channel::Batt) = 14.1 + 0.05 * std::sin(s);
    at(v, Channel::IgnAdv) = 12 + std::sin(s * 0.9);
    at(v, Channel::OilPress) = 180 + 5 * std::sin(s * 0.7);
    at(v, Channel::OilTemp) = 92 + 0.5 * std::sin(s / 30);
    at(v, Channel::FuelPress) = 300 + 3 * std::sin(s * 2);
    at(v, Channel::Egt1) = 420 + 10 * std::sin(s / 4);
    at(v, Channel::Gear) = 0;
    at(v, Channel::Speed) = 0;
    at(v, Channel::ProtectionFlags) = 0;
}

// Everything moving, as the mock server's demo values (tools/mock_server.mjs, fakeValues).
void drive(double s, double* v) {
    const double wave = std::sin(s / 2);
    at(v, Channel::Rpm) = 900 + 3000 * (1 + wave);
    at(v, Channel::Tps) = 50 + 45 * wave;
    at(v, Channel::Map) = 30 + 30 * (1 + wave);
    at(v, Channel::Clt) = 88 + 2 * std::sin(s / 20);
    at(v, Channel::Iat) = 31 + std::sin(s / 15);
    at(v, Channel::Afr) = 14.7 + 1.5 * std::sin(s * 1.3);
    at(v, Channel::Lambda) = at(v, Channel::Afr) / 14.7;
    at(v, Channel::AfrTarget) = 14.7;
    at(v, Channel::LambdaTarget) = 1.0;
    at(v, Channel::Batt) = 13.8 + 0.2 * std::sin(s);
    at(v, Channel::IgnAdv) = 18 + 6 * wave;
    at(v, Channel::OilPress) = 300 + 150 * wave;
    at(v, Channel::OilTemp) = 95 + 3 * std::sin(s / 30);
    at(v, Channel::FuelPress) = 300;
    at(v, Channel::Egt1) = 650 + 100 * std::sin(s / 3);
    at(v, Channel::Gear) = 1 + std::fmod(std::floor(s / 8), 5);
    at(v, Channel::Speed) = 80 + 20 * std::sin(s / 5);
    at(v, Channel::ProtectionFlags) = std::fmod(std::floor(s / 4), 3) == 2 ? 2 : 0;  // oil pressure now and then
}

// Cold start: from 20 °C to working temperature in about five minutes, then steady.
void warmup(double s, double* v) {
    idle(s, v);
    const double clt = 1 - std::exp(-s / 90);
    const double oil = 1 - std::exp(-s / 150);
    at(v, Channel::Clt) = 20 + 70 * clt;
    at(v, Channel::OilTemp) = 20 + 80 * oil;
    at(v, Channel::Iat) = 20 + 10 * (1 - std::exp(-s / 120));
    at(v, Channel::Rpm) += 400 * (1 - clt);              // fast idle while cold
    at(v, Channel::OilPress) = 400 - 220 * oil;          // thick oil: high pressure
    at(v, Channel::Afr) = 13.2 + 1.5 * clt;              // rich while cold
    at(v, Channel::Lambda) = at(v, Channel::Afr) / 14.7;
    at(v, Channel::AfrTarget) = at(v, Channel::Afr);
    at(v, Channel::LambdaTarget) = at(v, Channel::Lambda);
}

void alerts(uint32_t tMs, double* v) {
    idle(tMs / 1000.0, v);
    const uint32_t phase = (tMs / kAlertPhaseMs) % 3;
    const uint32_t u = tMs % kAlertPhaseMs;
    if (u >= 7000) return;                                 // normal for the last 3 s
    const double f = u < 5000 ? u / 5000.0 : 1.0;          // to the extreme in 5 s, then hold
    if (phase == 0) at(v, Channel::Clt) = 95 + (kAlertCltHot - 95) * f;
    if (phase == 1) at(v, Channel::OilPress) = 300 + (kAlertOilPressLow - 300) * f;
    if (phase == 2) at(v, Channel::Batt) = 13.8 + (kAlertBattLow - 13.8) * f;
}

// The channels Limits takes in turn: all but the bit mask, whose plausible range is its
// whole 16 bits.
constexpr size_t kLimitChannels = kChannelCount - 1;

Channel limitsChannelAt(size_t k) {
    size_t n = 0;
    for (size_t c = 0; c < kChannelCount; ++c) {
        if (Channel(c) == Channel::ProtectionFlags) continue;
        if (n++ == k) return Channel(c);
    }
    return Channel::Count;
}

}  // namespace

const char* scenarioName(Scenario s) {
    return size_t(s) < kScenarioCount ? kNames[size_t(s)] : "?";
}

bool scenarioFromName(const char* name, Scenario& out) {
    if (name == nullptr) return false;
    for (size_t i = 0; i < kScenarioCount; ++i) {
        const char* a = kNames[i];
        const char* b = name;
        while (*a && *b && std::tolower(static_cast<unsigned char>(*b)) == *a) ++a, ++b;
        if (*a == '\0' && *b == '\0') {
            out = Scenario(i);
            return true;
        }
    }
    return false;
}

Channel limitsChannel(uint32_t tMs) {
    if (tMs % kLimitsStepMs >= kLimitsOutMs) return Channel::Count;
    return limitsChannelAt((tMs / kLimitsStepMs) % kLimitChannels);
}

void scenarioValues(Scenario s, uint32_t tMs, const double* fixed, double out[kChannelCount]) {
    const double sec = tMs / 1000.0;
    switch (s) {
        case Scenario::Sweep: {
            idle(sec, out);
            const uint32_t u = tMs % kSweepPeriodMs;
            const uint32_t half = kSweepPeriodMs / 2;
            const double f = u < half ? double(u) / half : double(kSweepPeriodMs - u) / half;
            at(out, Channel::Rpm) = kSweepLowRpm + (kSweepHighRpm - kSweepLowRpm) * f;
            at(out, Channel::Tps) = 2 + 96 * f;
            at(out, Channel::Map) = 35 + 65 * f;
            at(out, Channel::IgnAdv) = 12 + 20 * f;
            at(out, Channel::OilPress) = 180 + 320 * f;
            break;
        }
        case Scenario::Drive:
        case Scenario::Dropout:
            drive(sec, out);
            break;
        case Scenario::Warmup:
            warmup(sec, out);
            break;
        case Scenario::Alerts:
            alerts(tMs, out);
            break;
        case Scenario::Flags:
            idle(sec, out);
            at(out, Channel::ProtectionFlags) = double(flagPattern(0xFFFF, tMs));
            break;
        case Scenario::Limits: {
            idle(sec, out);
            const Channel c = limitsChannel(tMs);
            if (c != Channel::Count) {
                const ChannelInfo& info = channelInfo(c);
                at(out, c) = info.plausibleMax + 0.1 * (double(info.plausibleMax) - info.plausibleMin);
            }
            break;
        }
        case Scenario::Fixed:
            idle(sec, out);
            if (fixed != nullptr) {
                for (size_t c = 0; c < kChannelCount; ++c) {
                    if (!std::isnan(fixed[c])) out[c] = fixed[c];
                }
            }
            break;
        case Scenario::Idle:
        default:
            idle(sec, out);
            break;
    }
}

int droppedMessage(Scenario s, uint32_t tMs, size_t messageCount) {
    if (s != Scenario::Dropout || messageCount == 0) return -1;
    if (tMs % kDropoutCycleMs < kDropoutCycleMs - kDropoutMs) return -1;
    return int((tMs / kDropoutCycleMs) % messageCount);
}

uint64_t flagPattern(uint64_t namedBits, uint32_t tMs) {
    int count = 0;
    for (uint64_t b = namedBits; b; b &= b - 1) ++count;
    if (count == 0) return 0;
    int k = int((tMs / kFlagStepMs) % uint32_t(count));
    for (uint64_t b = namedBits; b; b &= b - 1) {
        if (k-- == 0) return b & (~b + 1);  // lowest bit still set
    }
    return 0;
}

}  // namespace sim
}  // namespace dash
