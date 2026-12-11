// Unit tests for the bench simulator's core (lib/dashcore sim_*): the generated ECU table.

#include <unity.h>

#include <cstring>
#include <set>
#include <string>
#include <utility>

#include "../../src/sim/generated/sim_ecus.h"
#include "dashcore/decoder.h"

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

    const SimSignal* oilp = findSignal(ecu("emu"), "OILP");
    TEST_ASSERT_NOT_NULL(oilp);
    TEST_ASSERT_TRUE(oilp->channel == Channel::OilPress);
    TEST_ASSERT_EQUAL_DOUBLE(100.0, oilp->scale);  // bar in the DBC, kPa on the dashboard
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_table_is_consistent);
    RUN_TEST(test_me442_table);
    RUN_TEST(test_haltech_and_emu_tables);
    return UNITY_END();
}
