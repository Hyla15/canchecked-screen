// Unit tests for the bench simulator's core (lib/dashcore sim_*): the generated ECU table,
// the message schedule and bus load, the scenarios, and the frames built from them.

#include <unity.h>

#include <cmath>
#include <cstring>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../../src/sim/generated/sim_ecus.h"
#include "dashcore/decoder.h"
#include "dashcore/sim_frames.h"
#include "dashcore/sim_scenario.h"
#include "dashcore/sim_schedule.h"

using namespace dash;
using namespace dash::sim;

namespace {

const SimEcu& ecu(const char* id) {
    for (const SimEcu& e : sim_ecus::kEcus) {
        if (std::strcmp(e.id, id) == 0) return e;
    }
    TEST_FAIL_MESSAGE(id);
    return sim_ecus::kEcus[0];
}

const SimSignal* findSignal(const SimEcu& e, const char* name) {
    for (uint16_t i = 0; i < e.signalCount; ++i) {
        if (std::strcmp(e.signals[i].name, name) == 0) return &e.signals[i];
    }
    return nullptr;
}

double valueOf(Scenario sc, Channel c, uint32_t tMs, const double* fixed = nullptr) {
    double v[kChannelCount];
    scenarioValues(sc, tMs, fixed, v);
    return v[size_t(c)];
}

// Decodes signal `s` from a frame the builder made.
double decodeSignal(const CanFrame& f, const SimSignal& s) {
    double v = NAN;
    TEST_ASSERT_TRUE_MESSAGE(decodePhysical(f.data, f.dlc, s.layout, v), s.name);
    return v;
}

}  // namespace

void setUp() {}
void tearDown() {}

// --- The generated table --------------------------------------------------------------

void test_table_is_consistent() {
    TEST_ASSERT_EQUAL(3, sim_ecus::kEcuCount);
    for (const SimEcu& e : sim_ecus::kEcus) {
        TEST_ASSERT_TRUE_MESSAGE(e.messageCount > 0, e.id);
        std::set<std::pair<bool, uint32_t>> ids;
        std::set<int> channels;
        uint16_t next = 0;
        for (uint16_t i = 0; i < e.messageCount; ++i) {
            const SimMessage& m = e.messages[i];
            TEST_ASSERT_TRUE_MESSAGE(ids.insert({m.ext, m.id}).second, m.name);
            TEST_ASSERT_TRUE_MESSAGE(m.ext ? m.id < (1u << 29) : m.id < 0x800u, m.name);
            TEST_ASSERT_TRUE_MESSAGE(m.dlc >= 1 && m.dlc <= 8, m.name);
            TEST_ASSERT_TRUE_MESSAGE(m.periodMs >= 5 && m.periodMs <= 10000, m.name);
            TEST_ASSERT_EQUAL_MESSAGE(next, m.firstSignal, m.name);  // signals in message order
            next = uint16_t(next + m.signalCount);
            for (uint16_t k = 0; k < m.signalCount; ++k) {
                const SimSignal& s = e.signals[m.firstSignal + k];
                const uint16_t bits = requiredBits(s.layout);
                TEST_ASSERT_TRUE_MESSAGE(bits > 0 && bits <= m.dlc * 8u, s.name);
                TEST_ASSERT_TRUE_MESSAGE(s.layout.factor != 0, s.name);
                if (s.kind == SignalKind::Channel) {
                    TEST_ASSERT_TRUE_MESSAGE(s.channel < Channel::Count, s.name);
                    TEST_ASSERT_TRUE_MESSAGE(channels.insert(int(s.channel)).second, s.name);
                    TEST_ASSERT_TRUE_MESSAGE(s.scale != 0, s.name);
                } else {
                    TEST_ASSERT_TRUE_MESSAGE(s.channel == Channel::Count, s.name);
                }
            }
        }
        TEST_ASSERT_EQUAL_MESSAGE(e.signalCount, next, e.id);
        TEST_ASSERT_TRUE_MESSAGE(channels.size() >= 14, e.id);
    }
}

void test_me442_table() {
    const SimEcu& e = ecu("me442");
    TEST_ASSERT_EQUAL(9, e.messageCount);
    for (uint16_t i = 0; i < e.messageCount; ++i) {
        TEST_ASSERT_EQUAL(e.messages[i].id == 0x340 ? 100 : 20, e.messages[i].periodMs);
    }
    const SimSignal* rpm = findSignal(e, "RPM");
    TEST_ASSERT_NOT_NULL(rpm);
    TEST_ASSERT_TRUE(rpm->kind == SignalKind::Channel && rpm->channel == Channel::Rpm);
    const SimSignal* eps = findSignal(e, "EPS_Ev_Msk");
    TEST_ASSERT_NOT_NULL(eps);
    TEST_ASSERT_TRUE(eps->channel == Channel::ProtectionFlags);
    TEST_ASSERT_TRUE(eps->flagBits == 0x7F);
}

void test_haltech_and_emu_tables() {
    const SimEcu& h = ecu("haltech");
    TEST_ASSERT_EQUAL(62, h.messageCount);
    const SimSignal* counter = findSignal(h, "Trigger_Counter");
    TEST_ASSERT_NOT_NULL(counter);
    TEST_ASSERT_TRUE(counter->kind == SignalKind::Counter);

    const SimSignal* oilp = findSignal(ecu("emu"), "OIL_PRESSURE");
    TEST_ASSERT_NOT_NULL(oilp);
    TEST_ASSERT_TRUE(oilp->channel == Channel::OilPress);
    TEST_ASSERT_EQUAL_DOUBLE(100.0, oilp->scale);  // bar in the DBC, kPa on the dashboard
}

// --- Schedule and bus load ----------------------------------------------------------------

void test_frame_bits() {
    TEST_ASSERT_EQUAL_UINT32(135, frameBitsWorstCase(false, 8));  // 111 + 24 stuff bits
    TEST_ASSERT_EQUAL_UINT32(55, frameBitsWorstCase(false, 0));
    TEST_ASSERT_EQUAL_UINT32(160, frameBitsWorstCase(true, 8));
    TEST_ASSERT_EQUAL_UINT32(160, frameBitsWorstCase(true, 15));  // DLC above 8 counts as 8
    // ME442: eight messages at 50 Hz and one at 10 Hz, 8 bytes each: about 11 % of 500 kbit/s.
    const double load = busShare(8 * 50 + 10, 135, 500000);
    TEST_ASSERT_DOUBLE_WITHIN(0.001, 0.1107, load);
    TEST_ASSERT_EQUAL_DOUBLE(0.0, busShare(100, 135, 0));
}

void test_schedule_rates() {
    Schedule sch;
    sch.reset({20, 20, 100, 0}, 1000);
    std::vector<int> sent(4, 0);
    for (uint32_t t = 1000; t < 3000; ++t) {
        for (int i; (i = sch.nextDue(t)) >= 0;) ++sent[size_t(i)];
    }
    TEST_ASSERT_EQUAL(100, sent[0]);  // 2 s at 50 Hz
    TEST_ASSERT_EQUAL(100, sent[1]);
    TEST_ASSERT_EQUAL(20, sent[2]);   // 10 Hz
    TEST_ASSERT_EQUAL(0, sent[3]);    // period 0: off
}

void test_schedule_spreads_first_frames() {
    Schedule sch;
    sch.reset({20, 20, 20, 20}, 0);
    std::vector<uint32_t> first(4, 0xFFFFFFFF);
    for (uint32_t t = 0; t < 40; ++t) {
        for (int i; (i = sch.nextDue(t)) >= 0;) {
            if (first[size_t(i)] == 0xFFFFFFFF) first[size_t(i)] = t;
        }
    }
    TEST_ASSERT_EQUAL_UINT32(0, first[0]);
    TEST_ASSERT_EQUAL_UINT32(5, first[1]);
    TEST_ASSERT_EQUAL_UINT32(10, first[2]);
    TEST_ASSERT_EQUAL_UINT32(15, first[3]);
}

void test_schedule_after_a_stall_and_across_the_wrap() {
    Schedule sch;
    const uint32_t start = 0xFFFFFF00u;  // 256 ms before millis() wraps
    sch.reset({10}, start);
    int n = 0;
    for (uint32_t k = 0; k < 1000; ++k) {  // 1 s, through the wrap-around
        for (int i; (i = sch.nextDue(start + k)) >= 0;) ++n;
    }
    TEST_ASSERT_EQUAL(100, n);

    // Half a second without polling: one frame, then the normal rate again, not 50 at once.
    const uint32_t later = start + 1000 + 500;
    TEST_ASSERT_EQUAL(0, sch.nextDue(later));
    TEST_ASSERT_EQUAL(-1, sch.nextDue(later));
    TEST_ASSERT_EQUAL(-1, sch.nextDue(later + 9));
    TEST_ASSERT_EQUAL(0, sch.nextDue(later + 10));

    // A new period takes effect from now.
    sch.setPeriod(0, 50, later + 10);
    TEST_ASSERT_EQUAL(-1, sch.nextDue(later + 59));
    TEST_ASSERT_EQUAL(0, sch.nextDue(later + 60));
    TEST_ASSERT_EQUAL(50, sch.period(0));
}

void test_schedule_takes_due_messages_in_turn() {
    Schedule sch;
    sch.reset({1, 1, 1}, 0);
    std::vector<int> order;
    for (uint32_t t = 10; t < 13; ++t) {
        int i = sch.nextDue(t);  // one per poll: every message still gets its turn
        TEST_ASSERT_TRUE(i >= 0);
        order.push_back(i);
    }
    TEST_ASSERT_EQUAL(0, order[0]);
    TEST_ASSERT_EQUAL(1, order[1]);
    TEST_ASSERT_EQUAL(2, order[2]);
}

// --- Scenarios --------------------------------------------------------------------------

void test_scenario_names() {
    for (size_t i = 0; i < kScenarioCount; ++i) {
        Scenario s = Scenario::Count;
        TEST_ASSERT_TRUE(scenarioFromName(scenarioName(Scenario(i)), s));
        TEST_ASSERT_EQUAL(int(i), int(s));
    }
    Scenario s = Scenario::Idle;
    TEST_ASSERT_TRUE(scenarioFromName("Sweep", s));
    TEST_ASSERT_TRUE(s == Scenario::Sweep);
    TEST_ASSERT_FALSE(scenarioFromName("swee", s));
    TEST_ASSERT_FALSE(scenarioFromName("sweeps", s));
    TEST_ASSERT_FALSE(scenarioFromName("", s));
    TEST_ASSERT_FALSE(scenarioFromName(nullptr, s));
}

// Every scenario but limits keeps every channel inside its plausible range, for an hour.
void test_scenarios_stay_plausible() {
    for (size_t i = 0; i < kScenarioCount; ++i) {
        const Scenario sc = Scenario(i);
        if (sc == Scenario::Limits) continue;
        for (uint32_t t = 0; t < 3600000; t += 250) {
            double v[kChannelCount];
            scenarioValues(sc, t, nullptr, v);
            for (size_t c = 0; c < kChannelCount; ++c) {
                const ChannelInfo& info = channelInfo(Channel(c));
                const bool ok = std::isfinite(v[c]) && v[c] >= info.plausibleMin && v[c] <= info.plausibleMax;
                if (!ok) {
                    std::string what = std::string(scenarioName(sc)) + " " + info.id + " at " + std::to_string(t);
                    TEST_FAIL_MESSAGE(what.c_str());
                }
            }
        }
    }
}

void test_sweep_passes_the_shift_rpm() {
    TEST_ASSERT_DOUBLE_WITHIN(0.5, kSweepLowRpm, valueOf(Scenario::Sweep, Channel::Rpm, 0));
    TEST_ASSERT_DOUBLE_WITHIN(0.5, kSweepHighRpm, valueOf(Scenario::Sweep, Channel::Rpm, kSweepPeriodMs / 2));
    TEST_ASSERT_DOUBLE_WITHIN(0.5, kSweepLowRpm, valueOf(Scenario::Sweep, Channel::Rpm, kSweepPeriodMs));
    TEST_ASSERT_TRUE(kSweepHighRpm > 6500);  // the shift lights' default shift RPM
    // Slowly: at 50 frames per second the RPM moves less than 40 between two frames.
    for (uint32_t t = 0; t < kSweepPeriodMs; t += 20) {
        const double step = std::fabs(valueOf(Scenario::Sweep, Channel::Rpm, t + 20) - valueOf(Scenario::Sweep, Channel::Rpm, t));
        TEST_ASSERT_TRUE(step < 40);
    }
}

void test_warmup_climbs_to_working_temperature() {
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 20, valueOf(Scenario::Warmup, Channel::Clt, 0));
    TEST_ASSERT_DOUBLE_WITHIN(0.01, 20, valueOf(Scenario::Warmup, Channel::OilTemp, 0));
    TEST_ASSERT_TRUE(valueOf(Scenario::Warmup, Channel::Clt, 600000) > 89);
    TEST_ASSERT_TRUE(valueOf(Scenario::Warmup, Channel::OilTemp, 900000) > 99);
    double last = 0;
    for (uint32_t t = 0; t < 600000; t += 1000) {
        const double clt = valueOf(Scenario::Warmup, Channel::Clt, t);
        TEST_ASSERT_TRUE(clt >= last);
        last = clt;
    }
}

void test_alerts_in_turn() {
    // Coolant first, then oil pressure, then the battery; each normal again at the end.
    TEST_ASSERT_DOUBLE_WITHIN(0.01, kAlertCltHot, valueOf(Scenario::Alerts, Channel::Clt, 6000));
    TEST_ASSERT_TRUE(valueOf(Scenario::Alerts, Channel::OilPress, 6000) > 150);
    TEST_ASSERT_TRUE(valueOf(Scenario::Alerts, Channel::Clt, 8000) < 90);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, kAlertOilPressLow, valueOf(Scenario::Alerts, Channel::OilPress, 16000));
    TEST_ASSERT_TRUE(valueOf(Scenario::Alerts, Channel::Clt, 16000) < 90);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, kAlertBattLow, valueOf(Scenario::Alerts, Channel::Batt, 26000));
    TEST_ASSERT_TRUE(valueOf(Scenario::Alerts, Channel::Batt, 28000) > 14);
    TEST_ASSERT_DOUBLE_WITHIN(0.01, kAlertCltHot, valueOf(Scenario::Alerts, Channel::Clt, 36000));  // and again
}

void test_limits_one_channel_at_a_time() {
    std::set<int> seen;
    for (uint32_t t = 0; t < kLimitsStepMs * kChannelCount; t += 500) {
        double v[kChannelCount];
        scenarioValues(Scenario::Limits, t, nullptr, v);
        const Channel out = limitsChannel(t);
        int outside = 0;
        for (size_t c = 0; c < kChannelCount; ++c) {
            const ChannelInfo& info = channelInfo(Channel(c));
            if (v[c] > info.plausibleMax || v[c] < info.plausibleMin) {
                ++outside;
                TEST_ASSERT_TRUE(Channel(c) == out);
            }
        }
        TEST_ASSERT_EQUAL(out == Channel::Count ? 0 : 1, outside);
        if (out != Channel::Count) seen.insert(int(out));
    }
    TEST_ASSERT_EQUAL(kChannelCount - 1, seen.size());  // all but the bit mask
    TEST_ASSERT_TRUE(seen.count(int(Channel::ProtectionFlags)) == 0);
}

void test_dropout_one_message_in_turn() {
    TEST_ASSERT_EQUAL(-1, droppedMessage(Scenario::Drive, 16000, 9));
    TEST_ASSERT_EQUAL(-1, droppedMessage(Scenario::Dropout, 0, 9));
    TEST_ASSERT_EQUAL(-1, droppedMessage(Scenario::Dropout, 14999, 9));
    TEST_ASSERT_EQUAL(0, droppedMessage(Scenario::Dropout, 15000, 9));
    TEST_ASSERT_EQUAL(0, droppedMessage(Scenario::Dropout, 19999, 9));
    TEST_ASSERT_EQUAL(-1, droppedMessage(Scenario::Dropout, 20000, 9));
    TEST_ASSERT_EQUAL(1, droppedMessage(Scenario::Dropout, 35000, 9));
    TEST_ASSERT_EQUAL(0, droppedMessage(Scenario::Dropout, 9 * 20000 + 15000, 9));
    TEST_ASSERT_EQUAL(-1, droppedMessage(Scenario::Dropout, 15000, 0));
}

void test_flag_pattern() {
    TEST_ASSERT_TRUE(flagPattern(0, 0) == 0);
    const uint64_t named = 0x7F;  // EPS_Ev_Msk: bits 0..6
    for (uint32_t k = 0; k < 14; ++k) {
        TEST_ASSERT_TRUE(flagPattern(named, k * kFlagStepMs) == (uint64_t(1) << (k % 7)));
    }
    TEST_ASSERT_TRUE(flagPattern(0x8000000000000101ull, 0) == 0x1);
    TEST_ASSERT_TRUE(flagPattern(0x8000000000000101ull, kFlagStepMs) == 0x100);
    TEST_ASSERT_TRUE(flagPattern(0x8000000000000101ull, 2 * kFlagStepMs) == 0x8000000000000000ull);
    TEST_ASSERT_EQUAL_DOUBLE(1.0, valueOf(Scenario::Flags, Channel::ProtectionFlags, 0));
    TEST_ASSERT_EQUAL_DOUBLE(2.0, valueOf(Scenario::Flags, Channel::ProtectionFlags, kFlagStepMs));
}

void test_fixed_values() {
    double fixed[kChannelCount];
    for (double& f : fixed) f = NAN;
    fixed[size_t(Channel::Clt)] = 104.5;
    TEST_ASSERT_EQUAL_DOUBLE(104.5, valueOf(Scenario::Fixed, Channel::Clt, 1234, fixed));
    TEST_ASSERT_EQUAL_DOUBLE(valueOf(Scenario::Idle, Channel::Rpm, 1234), valueOf(Scenario::Fixed, Channel::Rpm, 1234, fixed));
    TEST_ASSERT_EQUAL_DOUBLE(valueOf(Scenario::Idle, Channel::Clt, 1234), valueOf(Scenario::Fixed, Channel::Clt, 1234, nullptr));
}

// --- Frames -----------------------------------------------------------------------------

// Every ECU, every scenario: the channel signals decode to the scenario's values, within
// half a step of the signal's resolution. (Limits is left out: its out-of-range value may be
// more than the signal's bits hold, and is then clamped.)
void test_frames_carry_the_scenario_values() {
    for (const SimEcu& e : sim_ecus::kEcus) {
        FrameBuilder fb;
        fb.setEcu(&e);
        for (size_t sc = 0; sc < kScenarioCount; ++sc) {
            if (Scenario(sc) == Scenario::Limits) continue;
            const bool flags = Scenario(sc) == Scenario::Flags;
            for (uint32_t t = 0; t < 60000; t += 1700) {
                double v[kChannelCount];
                scenarioValues(Scenario(sc), t, nullptr, v);
                for (uint16_t i = 0; i < e.messageCount; ++i) {
                    CanFrame f;
                    TEST_ASSERT_TRUE(fb.build(i, t, v, flags, f));
                    const SimMessage& m = e.messages[i];
                    TEST_ASSERT_EQUAL_UINT32(m.id, f.id);
                    TEST_ASSERT_EQUAL(m.ext, f.extended);
                    TEST_ASSERT_EQUAL(m.dlc, f.dlc);
                    for (uint16_t k = 0; k < m.signalCount; ++k) {
                        const SimSignal& s = e.signals[m.firstSignal + k];
                        if (s.kind != SignalKind::Channel || (s.flagBits && flags)) continue;
                        const double want = v[size_t(s.channel)];
                        const double got = decodeSignal(f, s) * s.scale + s.convOffset;
                        const double step = std::fabs(s.layout.factor * s.scale);
                        if (std::fabs(got - want) > step / 2 + 1e-6) {
                            const std::string what = std::string(e.id) + " " + s.name + " " + scenarioName(Scenario(sc)) +
                                                     ": want " + std::to_string(want) + ", got " + std::to_string(got);
                            TEST_FAIL_MESSAGE(what.c_str());
                        }
                    }
                }
            }
        }
    }
}

void test_frames_counters_mux_waves_and_flags() {
    static const SimSignal signals[] = {
        {"Mux", {0, 4, ByteOrder::Intel, false, ValueType::Integer, 1, 0}, SignalKind::Multiplexor, Channel::Count, 1, 0, 0, 15, 0},
        {"Alive_Counter", {4, 4, ByteOrder::Intel, false, ValueType::Integer, 1, 0}, SignalKind::Counter, Channel::Count, 1, 0, 0, 0, 0},
        {"Press", {15, 16, ByteOrder::Motorola, false, ValueType::Integer, 0.01, 0}, SignalKind::Channel, Channel::OilPress, 100, 0, 0, 0, 0},
        {"Temp", {24, 8, ByteOrder::Intel, true, ValueType::Integer, 1, 0}, SignalKind::Wave, Channel::Count, 1, 0, -40, 215, 0},
        {"Small", {32, 8, ByteOrder::Intel, false, ValueType::Integer, 0.1, 0}, SignalKind::Wave, Channel::Count, 1, 0, 2, 5, 0},
        {"Errors", {40, 8, ByteOrder::Intel, false, ValueType::Integer, 1, 0}, SignalKind::Wave, Channel::Count, 1, 0, 0, 0, 0x16},
        {"Prot", {48, 16, ByteOrder::Intel, false, ValueType::Integer, 1, 0}, SignalKind::Channel, Channel::ProtectionFlags, 1, 0, 0, 0, 0x3},
    };
    static const SimMessage messages[] = {{"Test", 0x18FF0A00, true, 8, 20, 0, 7}};
    static const SimEcu ecu = {"test", "Test", "test.dbc", messages, 1, signals, 7};

    FrameBuilder fb;
    fb.setEcu(&ecu);
    TEST_ASSERT_TRUE(fb.ecu() == &ecu);
    double v[kChannelCount];
    scenarioValues(Scenario::Drive, 0, nullptr, v);
    v[size_t(Channel::OilPress)] = 345;  // kPa; the signal is in bar
    v[size_t(Channel::ProtectionFlags)] = 2;
    CanFrame f;
    for (uint32_t n = 0; n < 20; ++n) {
        TEST_ASSERT_TRUE(fb.build(0, n * 20, v, false, f));
        TEST_ASSERT_TRUE(f.extended);
        TEST_ASSERT_EQUAL_UINT32(0x18FF0A00, f.id);
        TEST_ASSERT_EQUAL_DOUBLE(0, decodeSignal(f, signals[0]));
        TEST_ASSERT_EQUAL_DOUBLE(double(n % 16), decodeSignal(f, signals[1]));  // wraps at 4 bits
        TEST_ASSERT_DOUBLE_WITHIN(0.006, 3.45, decodeSignal(f, signals[2]));
        const double temp = decodeSignal(f, signals[3]);
        TEST_ASSERT_TRUE(temp >= -40 && temp <= -30);
        const double small = decodeSignal(f, signals[4]);
        TEST_ASSERT_TRUE(small >= 2 - 0.05 && small <= 5 + 0.05);
        TEST_ASSERT_EQUAL_DOUBLE(0, decodeSignal(f, signals[5]));  // a bit mask stays quiet
        TEST_ASSERT_EQUAL_DOUBLE(2, decodeSignal(f, signals[6]));  // carries the channel
    }
    // In the Flags scenario, both bit masks step through the bits their DBC names.
    TEST_ASSERT_TRUE(fb.build(0, 0, v, true, f));
    TEST_ASSERT_EQUAL_DOUBLE(0x2, decodeSignal(f, signals[5]));
    TEST_ASSERT_EQUAL_DOUBLE(0x1, decodeSignal(f, signals[6]));
    TEST_ASSERT_TRUE(fb.build(0, 2 * kFlagStepMs, v, true, f));
    TEST_ASSERT_EQUAL_DOUBLE(0x10, decodeSignal(f, signals[5]));
    TEST_ASSERT_EQUAL_DOUBLE(0x1, decodeSignal(f, signals[6]));
    // A channel without a value (NaN) gets the wave instead.
    v[size_t(Channel::OilPress)] = NAN;
    TEST_ASSERT_TRUE(fb.build(0, 0, v, false, f));
    TEST_ASSERT_TRUE(decodeSignal(f, signals[2]) >= 0 && decodeSignal(f, signals[2]) <= 10);
    // Out of range.
    TEST_ASSERT_FALSE(fb.build(1, 0, v, false, f));
    // A new ECU restarts the counters.
    fb.setEcu(&ecu);
    TEST_ASSERT_TRUE(fb.build(0, 0, v, false, f));
    TEST_ASSERT_EQUAL_DOUBLE(0, decodeSignal(f, signals[1]));
}

void test_channel_signal_lookup() {
    const SimEcu& e = ecu("me442");
    const SimMessage* m = nullptr;
    const SimSignal* s = channelSignal(e, Channel::Clt, &m);
    TEST_ASSERT_NOT_NULL(s);
    TEST_ASSERT_EQUAL_STRING("CLT", s->name);
    TEST_ASSERT_EQUAL_UINT32(0x304, m->id);
    TEST_ASSERT_NULL(channelSignal(e, Channel::Lambda));  // the ME442 sends AFR
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_table_is_consistent);
    RUN_TEST(test_me442_table);
    RUN_TEST(test_haltech_and_emu_tables);
    RUN_TEST(test_frame_bits);
    RUN_TEST(test_schedule_rates);
    RUN_TEST(test_schedule_spreads_first_frames);
    RUN_TEST(test_schedule_after_a_stall_and_across_the_wrap);
    RUN_TEST(test_schedule_takes_due_messages_in_turn);
    RUN_TEST(test_scenario_names);
    RUN_TEST(test_scenarios_stay_plausible);
    RUN_TEST(test_sweep_passes_the_shift_rpm);
    RUN_TEST(test_warmup_climbs_to_working_temperature);
    RUN_TEST(test_alerts_in_turn);
    RUN_TEST(test_limits_one_channel_at_a_time);
    RUN_TEST(test_dropout_one_message_in_turn);
    RUN_TEST(test_flag_pattern);
    RUN_TEST(test_fixed_values);
    RUN_TEST(test_frames_carry_the_scenario_values);
    RUN_TEST(test_frames_counters_mux_waves_and_flags);
    RUN_TEST(test_channel_signal_lookup);
    return UNITY_END();
}
