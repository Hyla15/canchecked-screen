// Unit tests for ValueTable (freshness, wrap-around) and FrameStats (rates, sorting).

#include <unity.h>

#include "dashcore/channels.h"
#include "dashcore/frame_stats.h"
#include "dashcore/value_table.h"

using dash::ValueState;

void setUp() {}
void tearDown() {}

void test_missing_until_written() {
    dash::ValueTable t(4);
    TEST_ASSERT_EQUAL(int(ValueState::Missing), int(t.read(0, 1000, 500).state));
    t.set(0, 42.5f, 1000);
    auto r = t.read(0, 1100, 500);
    TEST_ASSERT_EQUAL(int(ValueState::Fresh), int(r.state));
    TEST_ASSERT_EQUAL_FLOAT(42.5f, r.value);
    TEST_ASSERT_EQUAL_UINT32(100, r.ageMs);
}

void test_stale_after_limit() {
    dash::ValueTable t(1);
    t.set(0, 1.0f, 1000);
    TEST_ASSERT_EQUAL(int(ValueState::Fresh), int(t.read(0, 1500, 500).state));
    TEST_ASSERT_EQUAL(int(ValueState::Stale), int(t.read(0, 1501, 500).state));
}

void test_millis_wraparound() {
    dash::ValueTable t(1);
    t.set(0, 7.0f, 0xFFFFFF00u);
    auto r = t.read(0, 0x00000010u, 500);  // 0x110 ms later, after wrap
    TEST_ASSERT_EQUAL(int(ValueState::Fresh), int(r.state));
    TEST_ASSERT_EQUAL_UINT32(0x110, r.ageMs);
}

// The display takes "now" once per frame, then draws for a few ms while the CAN task keeps
// writing: a value stamped after the reader's "now" is new, not 49 days old.
void test_written_after_reader_now_is_fresh() {
    dash::ValueTable t(1);
    t.set(0, 3.0f, 1012);
    auto r = t.read(0, 1000, 500);
    TEST_ASSERT_EQUAL(int(ValueState::Fresh), int(r.state));
    TEST_ASSERT_EQUAL_UINT32(0, r.ageMs);

    t.set(0, 3.0f, 0x00000004u);  // also across the millis() wrap
    r = t.read(0, 0xFFFFFFF0u, 500);
    TEST_ASSERT_EQUAL(int(ValueState::Fresh), int(r.state));

    // Far "ahead" is not a race but a value from long ago: stale.
    t.set(0, 3.0f, 1000 + dash::ValueTable::kMaxAheadMs + 1);
    TEST_ASSERT_EQUAL(int(ValueState::Stale), int(t.read(0, 1000, 500).state));
}

void test_clear_and_out_of_range() {
    dash::ValueTable t(2);
    t.set(1, 3.0f, 10);
    t.clear(1);
    TEST_ASSERT_EQUAL(int(ValueState::Missing), int(t.read(1, 10, 500).state));
    t.set(5, 1.0f, 10);  // ignored, no crash
    TEST_ASSERT_EQUAL(int(ValueState::Missing), int(t.read(5, 10, 500).state));
}

dash::CanFrame frame(uint32_t id, bool ext, uint32_t ts) {
    dash::CanFrame f;
    f.id = id;
    f.extended = ext;
    f.dlc = 8;
    f.data[0] = uint8_t(id);
    f.timestampMs = ts;
    return f;
}

void test_frame_stats_rate_and_sort() {
    dash::FrameStats s(16, 1000);
    s.tick(0);
    for (uint32_t i = 0; i < 50; ++i) s.record(frame(0x300, false, i * 20));
    for (uint32_t i = 0; i < 10; ++i) s.record(frame(0x100, false, i * 100));
    s.record(frame(0x100, true, 500));  // extended 0x100 is a different ID
    s.tick(1000);

    dash::FrameStatsEntry out[8];
    size_t n = s.snapshot(out, 8);
    TEST_ASSERT_EQUAL_size_t(3, n);
    TEST_ASSERT_EQUAL_HEX32(0x100, out[0].id);
    TEST_ASSERT_FALSE(out[0].extended);
    TEST_ASSERT_EQUAL_FLOAT(10.0f, out[0].rateHz);
    TEST_ASSERT_EQUAL_HEX32(0x300, out[1].id);
    TEST_ASSERT_EQUAL_FLOAT(50.0f, out[1].rateHz);
    TEST_ASSERT_EQUAL_UINT32(50, out[1].total);
    TEST_ASSERT_TRUE(out[2].extended);
}

void test_frame_stats_bounded_snapshot_keeps_lowest() {
    dash::FrameStats s(16, 1000);
    const uint32_t ids[] = {0x500, 0x100, 0x400, 0x200, 0x300};
    for (uint32_t id : ids) s.record(frame(id, false, 0));
    dash::FrameStatsEntry out[2];
    TEST_ASSERT_EQUAL_size_t(2, s.snapshot(out, 2));
    TEST_ASSERT_EQUAL_HEX32(0x100, out[0].id);
    TEST_ASSERT_EQUAL_HEX32(0x200, out[1].id);
}

void test_frame_stats_capacity_limit() {
    dash::FrameStats s(4, 1000);  // at most 3 IDs (3/4 load factor)
    for (uint32_t id = 1; id <= 5; ++id) s.record(frame(id, false, 0));
    TEST_ASSERT_EQUAL_size_t(3, s.size());
    TEST_ASSERT_EQUAL_UINT32(2, s.untracked());
}

void test_channel_lookup() {
    dash::Channel ch;
    TEST_ASSERT_TRUE(dash::channelFromId("clt", ch));
    TEST_ASSERT_EQUAL(int(dash::Channel::Clt), int(ch));
    TEST_ASSERT_EQUAL_STRING("rpm", dash::channelInfo(dash::Channel::Rpm).id);
    TEST_ASSERT_FALSE(dash::channelFromId("nope", ch));
    // every entry is at its own index
    for (size_t i = 0; i < dash::kChannelCount; ++i) {
        TEST_ASSERT_EQUAL(int(i), int(dash::channelInfo(dash::Channel(i)).channel));
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_missing_until_written);
    RUN_TEST(test_stale_after_limit);
    RUN_TEST(test_millis_wraparound);
    RUN_TEST(test_written_after_reader_now_is_fresh);
    RUN_TEST(test_clear_and_out_of_range);
    RUN_TEST(test_frame_stats_rate_and_sort);
    RUN_TEST(test_frame_stats_bounded_snapshot_keeps_lowest);
    RUN_TEST(test_frame_stats_capacity_limit);
    RUN_TEST(test_channel_lookup);
    return UNITY_END();
}
