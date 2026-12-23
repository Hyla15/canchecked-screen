// Unit tests for ValueTable (freshness, wrap-around) and FrameStats (rates, sorting).

#include <unity.h>

#include <atomic>
#include <thread>
#include <vector>

#include "dashcore/channels.h"
#include "dashcore/frame_stats.h"
#include "dashcore/ms_time.h"
#include "dashcore/value_smoother.h"
#include "dashcore/value_table.h"

using dash::ValueReading;
using dash::ValueSmoother;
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

void test_a_slow_value_stays_through_two_lost_frames() {
    dash::ValueTable t(1);
    uint32_t now = 1000;
    for (int i = 0; i < 10; ++i, now += 200) t.set(0, 90.0f, now);  // 5 Hz, as Haltech's temperatures
    const uint32_t last = now - 200;
    TEST_ASSERT_EQUAL(int(ValueState::Fresh), int(t.read(0, last + 650, 500).state));  // two lost
    TEST_ASSERT_EQUAL(int(ValueState::Stale), int(t.read(0, last + 701, 500).state));  // three lost
}

void test_a_fast_value_keeps_the_limit() {
    dash::ValueTable t(1);
    uint32_t now = 1000;
    for (int i = 0; i < 10; ++i, now += 20) t.set(0, 3000.0f, now);
    const uint32_t last = now - 20;
    TEST_ASSERT_EQUAL(int(ValueState::Fresh), int(t.read(0, last + 500, 500).state));
    TEST_ASSERT_EQUAL(int(ValueState::Stale), int(t.read(0, last + 501, 500).state));
}

void test_the_slowest_values_are_stale_after_three_seconds() {
    dash::ValueTable t(1);
    for (uint32_t i = 0; i < 5; ++i) t.set(0, 1.0f, i * 1000);  // 1 Hz: no blinking
    TEST_ASSERT_EQUAL(int(ValueState::Fresh), int(t.read(0, 4999, 500).state));
    for (uint32_t i = 1; i < 5; ++i) t.set(0, 1.0f, 4000 + i * 10000);
    TEST_ASSERT_EQUAL(int(ValueState::Fresh), int(t.read(0, 47000, 500).state));
    TEST_ASSERT_EQUAL(int(ValueState::Stale), int(t.read(0, 47001, 500).state));
}

void test_after_a_drop_out_the_limit_is_soon_back() {
    dash::ValueTable t(1);
    for (uint32_t i = 0; i < 10; ++i) t.set(0, 1.0f, 1000 + i * 200);
    uint32_t now = 60000;  // a minute without it
    for (int i = 0; i < 10; ++i, now += 200) t.set(0, 1.0f, now);
    TEST_ASSERT_EQUAL(int(ValueState::Stale), int(t.read(0, now - 200 + 720, 500).state));
    // Cleared (a new profile): the period starts again.
    t.clear(0);
    t.set(0, 1.0f, now);
    TEST_ASSERT_EQUAL(int(ValueState::Stale), int(t.read(0, now + 501, 500).state));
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
    t.set(0, 3.0f, 1000 + dash::kMsMostAhead + 1);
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

void test_frame_stats_with_hundreds_of_ids() {
    dash::FrameStats s(512, 1000);
    s.tick(0);
    TEST_ASSERT_EQUAL_size_t(384, s.most());
    // Standard and extended, in an order that is all over the place; every one ten times.
    for (uint32_t round = 0; round < 10; ++round) {
        for (uint32_t i = 0; i < 300; ++i) {
            const uint32_t k = i * 7919 % 300;
            s.record(frame(k % 2 ? k * 6 : 0x18FF0000u + k, k % 2 == 0, round * 100));
        }
    }
    s.tick(1000);
    std::vector<dash::FrameStatsEntry> all(s.most());
    const size_t n = s.copy(all.data());
    TEST_ASSERT_EQUAL_size_t(300, n);
    TEST_ASSERT_EQUAL_UINT32(0, s.untracked());
    dash::FrameStats::sort(all.data(), n);
    for (size_t i = 0; i < n; ++i) {
        TEST_ASSERT_EQUAL_UINT32(10, all[i].total);
        TEST_ASSERT_EQUAL_FLOAT(10.0f, all[i].rateHz);
        TEST_ASSERT_EQUAL(i >= 150, all[i].extended);
        if (i > 0 && all[i].extended == all[i - 1].extended) TEST_ASSERT_TRUE(all[i - 1].id < all[i].id);
    }
    // More than fit: those that came first stay, and the rest is counted.
    for (uint32_t id = 0; id < 200; ++id) s.record(frame(0x1000000u + id, true, 2000));
    TEST_ASSERT_EQUAL_size_t(384, s.size());
    TEST_ASSERT_EQUAL_size_t(384, s.copy(all.data()));
    TEST_ASSERT_EQUAL_UINT32(116, s.untracked());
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

ValueReading fresh(float v) {
    ValueReading r;
    r.state = ValueState::Fresh;
    r.value = v;
    return r;
}

ValueReading stale() {
    ValueReading r;
    r.state = ValueState::Stale;
    return r;
}

void test_smoother_interval_zero_passes_everything() {
    ValueSmoother s;
    s.setInterval(0);
    TEST_ASSERT_TRUE(s.feed(fresh(1), 0));
    TEST_ASSERT_TRUE(s.feed(fresh(2), 1));
    TEST_ASSERT_EQUAL_FLOAT(2, s.shown().value);
}

void test_smoother_averages_per_interval() {
    ValueSmoother s;
    s.setInterval(200);
    // The first value shows at once.
    TEST_ASSERT_TRUE(s.feed(fresh(14.0f), 1000));
    TEST_ASSERT_EQUAL_FLOAT(14.0f, s.shown().value);
    // Within the interval nothing new is shown.
    TEST_ASSERT_FALSE(s.feed(fresh(15.0f), 1033));
    TEST_ASSERT_FALSE(s.feed(fresh(13.0f), 1066));
    TEST_ASSERT_FALSE(s.feed(fresh(16.0f), 1100));
    TEST_ASSERT_EQUAL_FLOAT(14.0f, s.shown().value);
    // After the interval: the average of the readings since the last one.
    TEST_ASSERT_TRUE(s.feed(fresh(12.0f), 1200));
    TEST_ASSERT_EQUAL_FLOAT((15.0f + 13.0f + 16.0f + 12.0f) / 4.0f, s.shown().value);
    // And the next interval starts afresh.
    TEST_ASSERT_FALSE(s.feed(fresh(10.0f), 1300));
    TEST_ASSERT_TRUE(s.feed(fresh(10.0f), 1400));
    TEST_ASSERT_EQUAL_FLOAT(10.0f, s.shown().value);
}

void test_smoother_shows_stale_and_return_at_once() {
    ValueSmoother s;
    s.setInterval(2000);
    TEST_ASSERT_TRUE(s.feed(fresh(5), 0));
    TEST_ASSERT_FALSE(s.feed(fresh(6), 10));
    // Going stale shows at once, not after 2 s.
    TEST_ASSERT_TRUE(s.feed(stale(), 20));
    TEST_ASSERT_EQUAL(int(ValueState::Stale), int(s.shown().state));
    TEST_ASSERT_FALSE(s.feed(stale(), 30));
    // Coming back shows at once too, with the new value (not mixed with the old ones).
    TEST_ASSERT_TRUE(s.feed(fresh(9), 40));
    TEST_ASSERT_EQUAL(int(ValueState::Fresh), int(s.shown().state));
    TEST_ASSERT_EQUAL_FLOAT(9, s.shown().value);
}

void test_smoother_missing_from_start_and_wraparound() {
    ValueSmoother s;
    s.setInterval(100);
    TEST_ASSERT_TRUE(s.feed(ValueReading{}, 0xFFFFFF00u));  // first call: draw "--"
    TEST_ASSERT_FALSE(s.feed(ValueReading{}, 0xFFFFFF10u));
    TEST_ASSERT_TRUE(s.feed(fresh(1), 0xFFFFFFF0u));
    TEST_ASSERT_FALSE(s.feed(fresh(3), 0x00000010u));  // 32 ms later across the wrap
    TEST_ASSERT_TRUE(s.feed(fresh(5), 0x00000060u));   // 112 ms later
    TEST_ASSERT_EQUAL_FLOAT(4, s.shown().value);
}

void test_clear_all() {
    dash::ValueTable t(3);
    for (size_t i = 0; i < 3; ++i) t.set(i, float(i), 100);
    t.clearAll();
    for (size_t i = 0; i < 3; ++i) TEST_ASSERT_EQUAL(int(ValueState::Missing), int(t.read(i, 100, 500).state));
}

// One writer (the CAN task) and several readers (display, web) at the same time: a reader must
// never see the value of one write with the time of another. The value is the time here.
void test_readers_never_see_half_a_write() {
    constexpr uint32_t kWrites = 200000;
    dash::ValueTable t(1);
    t.set(0, 1.0f, 1);
    std::atomic<bool> done{false};
    std::atomic<uint32_t> torn{0}, backwards{0}, reads{0};
    const auto reader = [&] {
        uint32_t last = 0;
        do {
            const ValueReading r = t.read(0, kWrites, 2 * kWrites);  // age = kWrites - time
            const uint32_t time = kWrites - r.ageMs;
            if (r.state != ValueState::Fresh || uint32_t(r.value) != time) ++torn;
            if (time < last) ++backwards;
            last = time;
            ++reads;
        } while (!done);
    };
    std::thread a(reader), b(reader);
    for (uint32_t i = 2; i <= kWrites; ++i) t.set(0, float(i), i);  // exact in a float
    done = true;
    a.join();
    b.join();
    TEST_ASSERT_TRUE(reads > 0);
    TEST_ASSERT_EQUAL_UINT32(0, torn.load());
    TEST_ASSERT_EQUAL_UINT32(0, backwards.load());
    TEST_ASSERT_EQUAL_FLOAT(float(kWrites), t.read(0, kWrites, 500).value);
}

void test_frame_stats_windows() {
    dash::FrameStats s(16, 0);  // 0: the default window of a second
    dash::FrameStatsEntry out[4];
    TEST_ASSERT_EQUAL_size_t(0, s.snapshot(out, 4));
    TEST_ASSERT_EQUAL_size_t(0, s.snapshot(nullptr, 4));
    s.tick(0);
    dash::CanFrame f = frame(0x123, false, 10);
    f.dlc = 15;  // a classic frame holds 8 bytes at most, whatever its length code says
    s.record(f);
    s.tick(999);  // not over yet
    TEST_ASSERT_EQUAL_size_t(1, s.snapshot(out, 4));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, out[0].rateHz);
    TEST_ASSERT_EQUAL(8, out[0].dlc);
    s.tick(2000);  // late: the rate is over the time that really went by
    s.snapshot(out, 4);
    TEST_ASSERT_EQUAL_FLOAT(0.5f, out[0].rateHz);
    s.tick(3000);  // nothing in the last window
    s.snapshot(out, 4);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, out[0].rateHz);
    TEST_ASSERT_EQUAL_UINT32(1, out[0].total);
    TEST_ASSERT_EQUAL_UINT32(10, out[0].lastMs);
}

void test_frame_stats_reset() {
    dash::FrameStats s(4, 1000);
    s.tick(0);
    for (uint32_t id = 1; id <= 5; ++id) s.record(frame(id, false, 0));
    s.reset();
    TEST_ASSERT_EQUAL_size_t(0, s.size());
    TEST_ASSERT_EQUAL_UINT32(0, s.untracked());
    dash::FrameStatsEntry out[4];
    TEST_ASSERT_EQUAL_size_t(0, s.snapshot(out, 4));
    // Counts again from here; the first window starts with the next tick.
    s.record(frame(9, false, 5000));
    s.tick(5000);
    s.record(frame(9, false, 5500));
    s.tick(6000);
    TEST_ASSERT_EQUAL_size_t(1, s.snapshot(out, 4));
    TEST_ASSERT_EQUAL_HEX32(9, out[0].id);
    TEST_ASSERT_EQUAL_UINT32(2, out[0].total);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, out[0].rateHz);
}

void test_what_is_weeks_old_is_forgotten() {
    // The ECU is off, but the dashboard stays on: 49.7 days later the stamp of the last reading comes round again.
    dash::ValueTable t(2);
    t.set(0, 42.0f, 5000);
    const uint64_t hour = 3600000, last = 5000 + 60 * 24 * hour;
    for (uint64_t now = 5000; now < last; now += hour / 4) {
        t.forgetOld(uint32_t(now));
        t.set(1, 1.0f, uint32_t(now));  // this one still comes in
        TEST_ASSERT_EQUAL_INT(int(dash::ValueState::Fresh), int(t.read(1, uint32_t(now), 500).state));
        const dash::ValueReading r = t.read(0, uint32_t(now), 500);
        if (now > 6000) TEST_ASSERT_TRUE(r.state != dash::ValueState::Fresh);
        if (now < 20 * 24 * hour && now > 6000) TEST_ASSERT_EQUAL_INT(int(dash::ValueState::Stale), int(r.state));
    }
    // The very minute in which it does.
    dash::ValueTable other(1);
    other.set(0, 42.0f, 5000);
    for (uint64_t now = 5000; now < (uint64_t(1) << 32) + 5000; now += hour) other.forgetOld(uint32_t(now));
    for (const int ms : {-59000, -1, 0, 1, 499}) {
        TEST_ASSERT_TRUE(other.read(0, uint32_t(5000 + ms), 500).state != dash::ValueState::Fresh);
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_missing_until_written);
    RUN_TEST(test_stale_after_limit);
    RUN_TEST(test_a_slow_value_stays_through_two_lost_frames);
    RUN_TEST(test_a_fast_value_keeps_the_limit);
    RUN_TEST(test_the_slowest_values_are_stale_after_three_seconds);
    RUN_TEST(test_after_a_drop_out_the_limit_is_soon_back);
    RUN_TEST(test_millis_wraparound);
    RUN_TEST(test_written_after_reader_now_is_fresh);
    RUN_TEST(test_clear_and_out_of_range);
    RUN_TEST(test_frame_stats_rate_and_sort);
    RUN_TEST(test_frame_stats_bounded_snapshot_keeps_lowest);
    RUN_TEST(test_frame_stats_capacity_limit);
    RUN_TEST(test_frame_stats_with_hundreds_of_ids);
    RUN_TEST(test_channel_lookup);
    RUN_TEST(test_smoother_interval_zero_passes_everything);
    RUN_TEST(test_smoother_averages_per_interval);
    RUN_TEST(test_smoother_shows_stale_and_return_at_once);
    RUN_TEST(test_smoother_missing_from_start_and_wraparound);
    RUN_TEST(test_clear_all);
    RUN_TEST(test_what_is_weeks_old_is_forgotten);
    RUN_TEST(test_readers_never_see_half_a_write);
    RUN_TEST(test_frame_stats_windows);
    RUN_TEST(test_frame_stats_reset);
    return UNITY_END();
}
