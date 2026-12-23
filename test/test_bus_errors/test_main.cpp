// Unit tests for dashcore/bus_errors.h: reading the TWAI controller's error code capture byte,
// counting the codes, the error rate of the last minute and the bit timing.

#include <unity.h>

#include <string>
#include <vector>

#include "dashcore/bus_errors.h"

using namespace dash;

void setUp() {}
void tearDown() {}

void test_kinds_from_the_type_bits() {
    TEST_ASSERT_EQUAL(int(BusErrorKind::Bit), int(busErrorKind(0x00 | 0x20 | 0x0A)));    // bit, rx, data
    TEST_ASSERT_EQUAL(int(BusErrorKind::Form), int(busErrorKind(0x40 | 0x1B)));          // form, tx, ACK delimiter
    TEST_ASSERT_EQUAL(int(BusErrorKind::Stuff), int(busErrorKind(0x80 | 0x20 | 0x0A)));  // stuff, rx, data
}

void test_other_errors_by_segment() {
    TEST_ASSERT_EQUAL(int(BusErrorKind::Ack), int(busErrorKind(0xC0 | 0x19)));         // no ACK while sending
    TEST_ASSERT_EQUAL(int(BusErrorKind::Crc), int(busErrorKind(0xC0 | 0x20 | 0x08)));  // CRC sequence
    TEST_ASSERT_EQUAL(int(BusErrorKind::Crc), int(busErrorKind(0xC0 | 0x20 | 0x18)));  // CRC delimiter
    TEST_ASSERT_EQUAL(int(BusErrorKind::Crc), int(busErrorKind(0xC0 | 0x20 | 0x1B)));  // ACK delimiter
    TEST_ASSERT_EQUAL(int(BusErrorKind::Other), int(busErrorKind(0xC0 | 0x20 | 0x17)));  // error delimiter
    // A bit error in the ACK slot is a bit error, not an ACK error.
    TEST_ASSERT_EQUAL(int(BusErrorKind::Bit), int(busErrorKind(0x20 | 0x19)));
}

void test_direction_and_segment() {
    TEST_ASSERT_TRUE(errorCodeWhileReceiving(0xF8));
    TEST_ASSERT_FALSE(errorCodeWhileReceiving(0xD9));
    TEST_ASSERT_EQUAL_UINT8(0x18, errorCodeSegment(0xF8));
    TEST_ASSERT_EQUAL_STRING("CRC delimiter", errorSegmentName(0x18));
    TEST_ASSERT_NULL(errorSegmentName(0x00));
}

void test_error_level() {
    TEST_ASSERT_TRUE(errorLevel(0, 0) == ErrorLevel::Active);
    TEST_ASSERT_TRUE(errorLevel(95, 95) == ErrorLevel::Active);
    TEST_ASSERT_TRUE(errorLevel(96, 0) == ErrorLevel::Warning);
    TEST_ASSERT_TRUE(errorLevel(0, 127) == ErrorLevel::Warning);
    TEST_ASSERT_TRUE(errorLevel(128, 0) == ErrorLevel::Passive);
    TEST_ASSERT_TRUE(errorLevel(3, 200) == ErrorLevel::Passive);
}

void test_make_bit_timing() {
    BitTiming t;
    TEST_ASSERT_TRUE(makeBitTiming(80000000, 250000, 875, 3, t));
    TEST_ASSERT_EQUAL_STRING("250 kbit/s: 80 MHz / 16 = 20 quanta, sample point 85.0 %, SJW 3", t.text().c_str());
    TEST_ASSERT_TRUE(makeBitTiming(80000000, 250000, 800, 4, t));
    TEST_ASSERT_EQUAL(15, t.tseg1);
    TEST_ASSERT_EQUAL(4, t.tseg2);
    TEST_ASSERT_EQUAL(4, t.sjw);
    TEST_ASSERT_TRUE(makeBitTiming(80000000, 1000000, 950, 4, t));  // SJW at most tseg2
    TEST_ASSERT_EQUAL(18, t.tseg1);
    TEST_ASSERT_EQUAL(1, t.tseg2);
    TEST_ASSERT_EQUAL(1, t.sjw);
    TEST_ASSERT_EQUAL(1000000, t.bitrate());
    TEST_ASSERT_TRUE(makeBitTiming(80000000, 125000, 100, 0, t));  // at least 2 quanta, SJW 1
    TEST_ASSERT_EQUAL(1, t.tseg1);
    TEST_ASSERT_EQUAL(1, t.sjw);
    TEST_ASSERT_FALSE(makeBitTiming(80000000, 300000, 875, 1, t));  // 80 MHz / 6 MHz
    TEST_ASSERT_FALSE(makeBitTiming(80000000, 0, 875, 1, t));

    for (uint32_t rate : {125000u, 250000u, 500000u, 1000000u}) {
        TEST_ASSERT_TRUE(standardBitTiming(80000000, rate, t));
        TEST_ASSERT_EQUAL(rate, t.bitrate());
        TEST_ASSERT_EQUAL(800, t.samplePointPermille());
        TEST_ASSERT_EQUAL(15, t.tseg1);
        TEST_ASSERT_EQUAL(4, t.tseg2);
        TEST_ASSERT_EQUAL(3, t.sjw);
    }
}

void test_describe() {
    TEST_ASSERT_EQUAL_STRING("0xF8 CRC while receiving, in the CRC delimiter", describeErrorCode(0xF8).c_str());
    TEST_ASSERT_EQUAL_STRING("0xD9 ACK while sending, in the ACK slot", describeErrorCode(0xD9).c_str());
    TEST_ASSERT_EQUAL_STRING("0xA0 stuff while receiving, in the segment 0x00", describeErrorCode(0xA0).c_str());
    TEST_ASSERT_EQUAL_STRING("0x00 no code captured", describeErrorCode(kNoErrorCode).c_str());
    TEST_ASSERT_EQUAL(int(BusErrorKind::Other), int(busErrorKind(kNoErrorCode)));
}

void test_counts() {
    ErrorCodeCounts c;
    TEST_ASSERT_EQUAL_UINT32(0, c.total());
    TEST_ASSERT_EQUAL_STRING("", c.codesText("  ", 5).c_str());
    for (int i = 0; i < 3; ++i) c.add(0xF8);
    c.add(0xAA);
    c.add(0xD9);
    TEST_ASSERT_EQUAL_UINT32(5, c.total());
    TEST_ASSERT_EQUAL_UINT32(3, c.ofKind(BusErrorKind::Crc));
    TEST_ASSERT_EQUAL_UINT32(1, c.ofKind(BusErrorKind::Stuff));
    TEST_ASSERT_EQUAL_UINT32(1, c.ofKind(BusErrorKind::Ack));
    uint32_t kinds[kBusErrorKinds];
    c.kinds(kinds);
    TEST_ASSERT_EQUAL_STRING("bit 0, stuff 1, form 0, CRC 3, ACK 1, other 0", busErrorKindsText(kinds).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "  -       3  0xF8 CRC while receiving, in the CRC delimiter\n"
        "  -       1  0xAA stuff while receiving, in the data field\n"
        "  -       1  0xD9 ACK while sending, in the ACK slot\n",
        c.codesText("  - ", 5).c_str());
    // Two lines at most: the most frequent code, then the rest summed up.
    TEST_ASSERT_EQUAL_STRING(
        "      3  0xF8 CRC while receiving, in the CRC delimiter\n"
        "      2  in 2 other codes\n",
        c.codesText("", 2).c_str());
    c.reset();
    TEST_ASSERT_EQUAL_UINT32(0, c.total());
}

void test_minute_rate_grows_to_a_minute() {
    MinuteRate r;
    TEST_ASSERT_EQUAL_UINT32(0, r.window().ms);
    r.reset(1000, 100, 7);
    for (uint32_t s = 1; s <= 30; ++s) r.sample(1000 + s * 1000, 100 + s * 400, 7 + s / 10);
    MinuteRate::Window w = r.window();
    TEST_ASSERT_EQUAL_UINT32(30000, w.ms);
    TEST_ASSERT_EQUAL_UINT32(12000, w.frames);
    TEST_ASSERT_EQUAL_UINT32(3, w.errors);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 100.0 * 3 / 12003, w.percent());

    for (uint32_t s = 31; s <= 200; ++s) r.sample(1000 + s * 1000, 100 + s * 400, 7);
    w = r.window();
    TEST_ASSERT_EQUAL_UINT32(60000, w.ms);
    TEST_ASSERT_EQUAL_UINT32(24000, w.frames);
    TEST_ASSERT_EQUAL_UINT32(0, w.errors);
}

void test_minute_rate_keeps_one_snapshot_a_second() {
    MinuteRate r;
    r.reset(0, 0, 0);
    for (uint32_t t = 100; t < 5000; t += 100) r.sample(t, t, 0);  // every 100 ms
    const MinuteRate::Window w = r.window();
    TEST_ASSERT_EQUAL_UINT32(4000, w.ms);  // snapshots at 0, 1000, ... 4000 ms
    TEST_ASSERT_EQUAL_UINT32(4000, w.frames);
}

void test_minute_rate_after_a_pause_and_across_the_wrap() {
    MinuteRate r;
    const uint32_t t0 = 0xFFFFFFFFu - 30000;
    r.reset(t0, 0xFFFFFF00u, 0);
    r.sample(t0 + 20000, 0xFFFFFF00u + 1000, 2);  // a 20 s pause between two samples
    r.sample(t0 + 50000, 0xFFFFFF00u + 3000, 2);  // past the wrap of millis() and the frame total
    MinuteRate::Window w = r.window();
    TEST_ASSERT_EQUAL_UINT32(50000, w.ms);
    TEST_ASSERT_EQUAL_UINT32(3000, w.frames);
    TEST_ASSERT_EQUAL_UINT32(2, w.errors);
    r.sample(t0 + 90000, 0xFFFFFF00u + 5000, 2);  // the first two snapshots are now too old
    w = r.window();
    TEST_ASSERT_EQUAL_UINT32(40000, w.ms);  // never longer than a minute
    TEST_ASSERT_EQUAL_UINT32(2000, w.frames);
    TEST_ASSERT_EQUAL_UINT32(0, w.errors);
}

void test_percent_without_frames() {
    MinuteRate::Window w;
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.0, w.percent());
    w.errors = 4;
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 100.0, w.percent());
}

void test_bit_timing() {
    BitTiming t;
    t.clockHz = 80000000;
    t.brp = 16;
    t.tseg1 = 15;
    t.tseg2 = 4;
    t.sjw = 3;
    TEST_ASSERT_EQUAL_UINT32(20, t.quanta());
    TEST_ASSERT_EQUAL_UINT32(250000, t.bitrate());
    TEST_ASSERT_EQUAL_UINT16(800, t.samplePointPermille());
    TEST_ASSERT_EQUAL_STRING("250 kbit/s: 80 MHz / 16 = 20 quanta, sample point 80.0 %, SJW 3", t.text().c_str());
    t.tripleSampling = true;
    t.brp = 4;
    t.tseg1 = 13;
    t.tseg2 = 2;
    TEST_ASSERT_EQUAL_UINT32(1250000, t.bitrate());
    TEST_ASSERT_EQUAL_UINT16(875, t.samplePointPermille());
    TEST_ASSERT_EQUAL_STRING("1250 kbit/s: 80 MHz / 4 = 16 quanta, sample point 87.5 %, SJW 3, triple sampling",
                             t.text().c_str());
    TEST_ASSERT_EQUAL_UINT32(0, BitTiming{}.bitrate());
}

void test_names_of_kinds_and_segments() {
    const char* const kinds[kBusErrorKinds] = {"bit", "stuff", "form", "CRC", "ACK", "other"};
    for (size_t k = 0; k < kBusErrorKinds; ++k) TEST_ASSERT_EQUAL_STRING(kinds[k], busErrorKindName(BusErrorKind(k)));

    // The codes the controller uses (SJA1000 data sheet) each have their own name; the others
    // have none.
    std::vector<std::string> names;
    for (int seg = 0; seg < 32; ++seg) {
        const char* name = errorSegmentName(uint8_t(seg));
        const bool used = (seg >= 0x02 && seg <= 0x0F) || (seg >= 0x11 && seg <= 0x13) || (seg >= 0x16 && seg <= 0x1C);
        TEST_ASSERT_EQUAL_MESSAGE(used, name != nullptr, std::to_string(seg).c_str());
        if (name == nullptr) continue;
        for (const std::string& n : names) TEST_ASSERT_TRUE_MESSAGE(n != name, name);
        names.push_back(name);
    }
    TEST_ASSERT_EQUAL_STRING("start of frame", errorSegmentName(0x03));
    TEST_ASSERT_EQUAL_STRING("data field", errorSegmentName(0x0A));
    TEST_ASSERT_EQUAL_STRING("end of frame", errorSegmentName(0x1A));
    TEST_ASSERT_EQUAL_STRING("0x2A bit while receiving, in the data field", describeErrorCode(0x2A).c_str());
    TEST_ASSERT_EQUAL_STRING("0xD9 ACK while sending, in the ACK slot", describeErrorCode(0xD9).c_str());
    TEST_ASSERT_EQUAL_STRING("0xFF other while receiving, in the segment 0x1F", describeErrorCode(0xFF).c_str());
    TEST_ASSERT_EQUAL_STRING("0x00 no code captured", describeErrorCode(kNoErrorCode).c_str());
}

void test_minute_rate_starts_with_its_first_sample() {
    MinuteRate rate;
    TEST_ASSERT_EQUAL_UINT32(0, rate.window().ms);
    TEST_ASSERT_EQUAL_DOUBLE(0, rate.window().percent());
    rate.sample(5000, 1000, 10);  // what went before does not count
    TEST_ASSERT_EQUAL_UINT32(0, rate.window().frames);
    rate.sample(6000, 1099, 11);
    const MinuteRate::Window w = rate.window();
    TEST_ASSERT_EQUAL_UINT32(1000, w.ms);
    TEST_ASSERT_EQUAL_UINT32(99, w.frames);
    TEST_ASSERT_EQUAL_UINT32(1, w.errors);
    TEST_ASSERT_EQUAL_DOUBLE(1.0, w.percent());
}

void test_a_storm_of_errors_leaves_time_for_the_rest() {
    dash::ErrorBudget b;
    // Nobody makes room: no limit (the simulator).
    for (int i = 0; i < 1000; ++i) TEST_ASSERT_TRUE(b.spend());

    // From the first time on there is one, and the interrupt goes off at the last error it has room for.
    uint32_t now = 0xFFFFFFFFu - 100;  // also across the wrap of millis()
    TEST_ASSERT_FALSE(b.refill(now));  // it was not off
    uint32_t counted = 0;
    bool on = true;
    for (int ms = 0; ms < 1000; ++ms, ++now) {
        if (b.refill(now)) on = true;
        for (int i = 0; i < 40 && on; ++i) {
            ++counted;
            on = b.spend();
        }
    }
    TEST_ASSERT_UINT32_WITHIN(30, 5000, counted);

    // A few errors now and then are all counted, and the interrupt never goes off.
    dash::ErrorBudget c;
    c.refill(0);
    for (uint32_t ms = 0; ms < 1000; ++ms) {
        TEST_ASSERT_FALSE(c.refill(ms));
        TEST_ASSERT_TRUE(c.spend());
        TEST_ASSERT_TRUE(c.spend());
    }
    // One that is still pending after it went off does no harm.
    dash::ErrorBudget d;
    d.refill(0);
    for (int i = 0; i < 24; ++i) TEST_ASSERT_TRUE(d.spend());
    TEST_ASSERT_FALSE(d.spend());
    TEST_ASSERT_FALSE(d.spend());
    TEST_ASSERT_FALSE(d.refill(4));
    TEST_ASSERT_TRUE(d.refill(5));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_kinds_from_the_type_bits);
    RUN_TEST(test_other_errors_by_segment);
    RUN_TEST(test_direction_and_segment);
    RUN_TEST(test_describe);
    RUN_TEST(test_make_bit_timing);
    RUN_TEST(test_error_level);
    RUN_TEST(test_counts);
    RUN_TEST(test_minute_rate_grows_to_a_minute);
    RUN_TEST(test_minute_rate_keeps_one_snapshot_a_second);
    RUN_TEST(test_minute_rate_after_a_pause_and_across_the_wrap);
    RUN_TEST(test_percent_without_frames);
    RUN_TEST(test_bit_timing);
    RUN_TEST(test_names_of_kinds_and_segments);
    RUN_TEST(test_minute_rate_starts_with_its_first_sample);
    RUN_TEST(test_a_storm_of_errors_leaves_time_for_the_rest);
    return UNITY_END();
}
