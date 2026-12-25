// Unit tests for dashcore/bus_guard.h: when the dashboard only listens, so that it does not disturb
// the ECU, and when it acknowledges again.

#include <unity.h>

#include <initializer_list>

#include "dashcore/bus_guard.h"
#include "dashcore/harm_limit.h"

using namespace dash;
using Change = BusGuard::Change;

void setUp() {}
void tearDown() {}

namespace {

// A bus with 400 frames per second, one call per second.
struct Bus {
    explicit Bus(bool acknowledges = true, uint32_t start = 1000) : guard(acknowledges), t(start) { guard.started(t); }

    Change second(uint32_t errors, uint32_t frames = 400) {
        t += BusGuard::kWindowMs;
        const Change c = guard.look(t, allFrames += frames, allErrors += errors);
        return c != Change::None ? c : guard.window(t, frames, errors);
    }
    // Seconds of this until something changes; 0 when nothing did in `max` seconds.
    int until(Change want, uint32_t errors, uint32_t frames = 400, int max = 1000) {
        for (int s = 1; s <= max; ++s) {
            const Change c = second(errors, frames);
            if (c == want) return s;
            TEST_ASSERT_EQUAL(int(Change::None), int(c));
        }
        return 0;
    }
    Bus& started() {
        TEST_ASSERT_EQUAL(int(Change::Checked), int(second(0)));
        return *this;
    }

    BusGuard guard;
    uint32_t t;
    uint32_t allFrames = 0, allErrors = 0;
};

}  // namespace

void test_it_listens_until_the_first_quiet_second() {
    Bus b;
    TEST_ASSERT_TRUE(b.guard.listening());
    TEST_ASSERT_EQUAL(int(Change::None), int(b.second(0, 0)));  // a silent bus
    TEST_ASSERT_EQUAL(int(Change::None), int(b.second(3)));     // 0.7 %
    TEST_ASSERT_TRUE(b.guard.listening());
    TEST_ASSERT_FALSE(b.guard.trouble());
    TEST_ASSERT_EQUAL(int(Change::Checked), int(b.second(0)));
    TEST_ASSERT_FALSE(b.guard.listening());

    // Nobody acknowledges, so the same frame fills the bus: 0.1 to 0.4 % errors is one or more in every second.
    for (const uint32_t errors : {4u, 16u}) {
        Bus full;
        TEST_ASSERT_EQUAL(1, full.until(Change::Checked, errors, 4000));
        TEST_ASSERT_FALSE(full.guard.listening());
    }
}

void test_a_wrong_bitrate_is_seen_in_a_second() {
    Bus b;
    TEST_ASSERT_EQUAL(int(Change::Trouble), int(b.second(20, 0)));
    TEST_ASSERT_TRUE(b.guard.reason() == BusGuard::Reason::NoFrames);
    TEST_ASSERT_EQUAL(0, b.until(Change::Back, 200, 0));  // for as long as it lasts
    TEST_ASSERT_EQUAL(0, b.until(Change::Back, 0, 0));    // and while nothing comes

    // Also when it worked before.
    Bus c;
    TEST_ASSERT_EQUAL(int(Change::Trouble), int(c.started().second(20, 0)));
    TEST_ASSERT_TRUE(c.guard.listening());
    Bus d;
    TEST_ASSERT_EQUAL(int(Change::None), int(d.started().second(19, 0)));
}

// The voltage dips right after the bitrate was found: the detection starts again, hears nothing and stops at another bitrate.
// Acknowledging there would answer every frame of the ECU with an error frame.
void test_another_bitrate_on_a_silent_bus_listens_first() {
    Bus b;
    b.started();
    TEST_ASSERT_FALSE(b.guard.listening());
    b.guard.unknown(b.t);
    TEST_ASSERT_TRUE(b.guard.listening());
    TEST_ASSERT_FALSE(b.guard.trouble());
    TEST_ASSERT_EQUAL(int(Change::Checked), int(b.second(0)));

    Bus c;  // in trouble it stays so, with its wait
    c.second(20, 0);
    c.guard.unknown(c.t);
    TEST_ASSERT_TRUE(c.guard.trouble());
}

void test_the_second_without_a_good_frame_starts_at_the_last_one() {
    Bus b;
    b.started();
    b.guard.look(b.t + 700, 700, 0);  // the last good frames, long after the window began
    int ms = 0;
    while (ms < 5000 && b.guard.look(b.t + 700 + uint32_t(ms += 100), 700, uint32_t(ms)) == Change::None) {}
    TEST_ASSERT_EQUAL(1000, ms);
    TEST_ASSERT_TRUE(b.guard.reason() == BusGuard::Reason::NoFrames);

    // The counters begin again with the controller: an error then is one, not four thousand million.
    Bus c;
    c.second(5000);
    c.guard.started(c.t);
    TEST_ASSERT_EQUAL(int(Change::None), int(c.guard.look(c.t + 1000, 0, 1)));

    // Errors on a silent bus now and then never add up.
    Bus d;
    d.started();
    for (int i = 0; i < 1000; ++i) TEST_ASSERT_EQUAL(int(Change::None), int(d.second(i % 10 == 0 ? 19 : 0, 0)));
}

void test_a_line_that_moves_without_a_frame_or_an_error() {
    // At a wrong bitrate two controllers can keep each other busy with overload frames, which are no errors.
    Bus b;
    b.started();
    for (int i = 0; i < 100; ++i) b.guard.line(i % 3 == 0);
    TEST_ASSERT_EQUAL(int(Change::Trouble), int(b.second(0, 0)));
    TEST_ASSERT_TRUE(b.guard.listening());
    TEST_ASSERT_TRUE(b.guard.reason() == BusGuard::Reason::NoFrames);

    // Between good frames it moves too.
    Bus c;
    c.started();
    for (int s = 0; s < 100; ++s) {
        for (int i = 0; i < 100; ++i) c.guard.line(i % 3 == 0);
        TEST_ASSERT_EQUAL(int(Change::None), int(c.second(0)));
    }
    // A silent bus is high, and one that is short-circuited or not connected can be low: neither moves. What the line
    // did before does not count.
    for (const bool low : {false, true}) {
        for (int s = 0; s < 100; ++s) {
            for (int i = 0; i < 100; ++i) c.guard.line(low);
            TEST_ASSERT_EQUAL(int(Change::None), int(c.second(0, 0)));
        }
    }
}

void test_errors_between_good_frames_make_it_listen_too() {
    // 2 % and more: five seconds of it.
    Bus b;
    TEST_ASSERT_EQUAL(5, b.started().until(Change::Trouble, 9));
    TEST_ASSERT_TRUE(b.guard.listening());
    TEST_ASSERT_TRUE(b.guard.reason() == BusGuard::Reason::ManyErrors);
    // 10 % and more, where the ECU can go bus-off: three.
    Bus c;
    TEST_ASSERT_EQUAL(3, c.started().until(Change::Trouble, 45));
    // They need not be in a row: every other second.
    Bus d;
    d.started();
    int seconds = 0;
    while (!d.guard.trouble() && seconds < 100) d.second(seconds++ % 2 == 0 ? 9 : 0);
    TEST_ASSERT_EQUAL(9, seconds);
    // On a slow bus too: one error in 40 frames.
    Bus e;
    TEST_ASSERT_EQUAL(5, e.started().until(Change::Trouble, 1, 40));
}

void test_it_listens_in_trouble_before_it_ever_acknowledged() {
    Bus b;
    TEST_ASSERT_EQUAL(5, b.until(Change::Trouble, 9));
    TEST_ASSERT_TRUE(b.guard.trouble());
}

void test_what_a_bus_that_works_shows_is_not_enough() {
    // The unlucky bit timing of the bench: 0.3 %.
    Bus b;
    TEST_ASSERT_EQUAL(0, b.started().until(Change::Trouble, 2));
    // A plug that bounces: 605 errors within two seconds.
    Bus c;
    c.started();
    TEST_ASSERT_EQUAL(int(Change::None), int(c.second(400, 100)));
    TEST_ASSERT_EQUAL(int(Change::None), int(c.second(205, 200)));
    TEST_ASSERT_EQUAL(0, c.until(Change::Trouble, 0));
    // One bad second in every ten.
    Bus d;
    d.started();
    for (int i = 0; i < 1000; ++i) TEST_ASSERT_EQUAL(int(Change::None), int(d.second(i % 10 == 0 ? 100 : 0)));
    // The ignition off.
    TEST_ASSERT_EQUAL(0, d.until(Change::Trouble, 0, 0));
}

void test_it_waits_longer_each_time() {
    Bus b;
    b.started();
    const int waits[] = {2, 10, 30, 60, 300, 300};
    uint32_t n = 0;
    for (const int wait : waits) {
        TEST_ASSERT_EQUAL(5, b.until(Change::Trouble, 9));
        TEST_ASSERT_EQUAL_UINT32(++n, b.guard.troubles());
        TEST_ASSERT_EQUAL_UINT32(uint32_t(wait) * 1000, b.guard.waitLeftMs(b.t));
        // Clean frames at once, as without an acknowledge: they do not count before the time is over.
        TEST_ASSERT_EQUAL(wait, b.until(Change::Back, 0));
        TEST_ASSERT_FALSE(b.guard.listening());
        TEST_ASSERT_EQUAL_UINT32(0, b.guard.waitLeftMs(b.t));
    }
    // The same for a wrong bitrate or a wire that comes and goes.
    TEST_ASSERT_EQUAL(int(Change::Trouble), int(b.second(50, 0)));
    TEST_ASSERT_EQUAL(300, b.until(Change::Back, 0));

    // Ten minutes without trouble: from the start again.
    TEST_ASSERT_EQUAL(0, b.until(Change::Trouble, 0, 400, 601));
    TEST_ASSERT_EQUAL(5, b.until(Change::Trouble, 9));
    TEST_ASSERT_EQUAL_UINT32(1, b.guard.troubles());
}

void test_alone_with_the_ecu_it_does_not_wait_long() {
    Bus b;
    b.started();
    const int waits[] = {2, 5, 10, 10, 10, 10, 10};
    for (const int wait : waits) {
        TEST_ASSERT_EQUAL(5, b.until(Change::Trouble, 9));
        TEST_ASSERT_FALSE(b.guard.alone());  // that has to show again each time
        b.guard.setAlone(true);
        TEST_ASSERT_TRUE(b.guard.alone());
        TEST_ASSERT_EQUAL_UINT32(uint32_t(wait) * 1000, b.guard.waitLeftMs(b.t));
        TEST_ASSERT_EQUAL(wait, b.until(Change::Back, 0));
        TEST_ASSERT_FALSE(b.guard.alone());
    }
    // It shows after a second or two, and another device can turn up.
    TEST_ASSERT_EQUAL(5, b.until(Change::Trouble, 9));
    TEST_ASSERT_EQUAL_UINT32(300000, b.guard.waitLeftMs(b.t));
    for (int s = 0; s < 3; ++s) TEST_ASSERT_EQUAL(int(Change::None), int(b.second(0)));
    b.guard.setAlone(true);
    TEST_ASSERT_EQUAL_UINT32(7000, b.guard.waitLeftMs(b.t));
    b.guard.setAlone(false);
    TEST_ASSERT_EQUAL_UINT32(297000, b.guard.waitLeftMs(b.t));
}

void test_many_errors_at_once_are_a_pause_first() {
    Bus b;
    b.started();
    uint32_t t = b.t, frames = 0;
    const auto pause = [&](uint32_t noiseMs) {
        TEST_ASSERT_EQUAL(int(Change::Pause), int(b.guard.tooMuch(t)));
        TEST_ASSERT_TRUE(b.guard.listening());
        TEST_ASSERT_TRUE(b.guard.pausing());
        TEST_ASSERT_FALSE(b.guard.trouble());
        TEST_ASSERT_EQUAL(int(Change::None), int(b.guard.tooMuch(t)));
        b.guard.started(t);
        frames = 0;
        uint32_t errors = 0;
        for (uint32_t ms = 100;; ms += 100) {
            errors += ms <= noiseMs ? 7 : 0;
            const Change c = b.guard.look(t += 100, frames += 30, errors);
            if (c == Change::None && ms < 5000) continue;
            TEST_ASSERT_EQUAL(int(Change::Checked), int(c));
            TEST_ASSERT_FALSE(b.guard.listening());
            return ms;
        }
    };
    TEST_ASSERT_EQUAL_UINT32(300, pause(0));
    t += 700;
    TEST_ASSERT_EQUAL_UINT32(800, pause(500));  // for as long as errors come
    for (int i = 0; i < 4; ++i) {
        t += 700;
        TEST_ASSERT_EQUAL_UINT32(300, pause(0));
    }
    t += 700;
    TEST_ASSERT_EQUAL(int(Change::Trouble), int(b.guard.tooMuch(t)));  // the seventh time in ten seconds
    TEST_ASSERT_EQUAL_UINT32(2000, b.guard.waitLeftMs(t));

    // Now and then it stays a pause.
    Bus c;
    c.started();
    for (int i = 0; i < 100; ++i) {
        TEST_ASSERT_EQUAL(int(Change::Pause), int(c.guard.tooMuch(c.t)));
        c.guard.started(c.t);
        TEST_ASSERT_EQUAL(int(Change::Checked), int(c.guard.look(c.t + 300, 100, 0)));
        c.guard.started(c.t += 2000);
    }
    // Only errors, or nothing at all, in a pause.
    Bus d;
    d.started().guard.tooMuch(d.t);
    d.guard.started(d.t);
    d.allFrames = d.allErrors = 0;
    TEST_ASSERT_EQUAL(int(Change::None), int(d.second(0, 0)));
    TEST_ASSERT_EQUAL(int(Change::Trouble), int(d.second(100, 0)));
}

// An ECU's controller by the CAN standard, and a dashboard whose contact is bad in every way that chance comes up with.
void test_the_ecu_does_not_go_bus_off() {
    uint32_t random = 12345;
    const auto below = [&random](uint32_t n) {
        random = random * 1664525u + 1013904223u;
        return (random >> 8) % n;
    };
    uint32_t highest = 0;
    int offWithout = 0;
    for (const bool limited : {true, false}) {
        for (int contact = 0; contact < 400; ++contact) {
            const uint32_t openUs = 50u << below(12), closedUs = 50u << below(14), frameUs = 130u << below(4);
            HarmLimit harm;
            BusGuard guard;
            uint32_t tec = 0, frames = 0, errors = 0, us = 0, ms = 1000, lookMs = 1000, windowMs = 1000, windowFrames = 0, windowErrors = 0;
            bool open = false;
            int32_t untilUs = 0;
            guard.started(ms);
            const auto start = [&] {
                guard.started(ms);
                frames = errors = windowFrames = windowErrors = 0;
                windowMs = ms;
            };
            for (int i = 0; i < 40000 && tec < 256; ++i) {
                us += frameUs;
                ms += us / 1000;
                us %= 1000;
                // Three seconds well, so that it acknowledges, and three seconds badly.
                const bool bad = (ms / 3000) % 2 == 1;
                bool changed = open && !bad;
                if (!bad) open = false;
                for (untilUs -= int32_t(frameUs); bad && untilUs <= 0; changed = true) {
                    open = !open;
                    untilUs += int32_t((open ? openUs : closedUs) / 2 + below(open ? openUs : closedUs));
                }
                const bool acknowledges = !guard.listening();
                if (changed) {  // it reads a part of the frame
                    ++errors;
                    if (acknowledges) {
                        tec += 8;
                        if (harm.error() && limited) {
                            guard.tooMuch(ms);
                            start();
                        }
                    }
                } else if (open || !acknowledges) {
                    if (tec < 128) tec += 8;  // nobody acknowledges
                    frames += !open;
                } else {
                    ++frames;
                    harm.frame();
                    if (tec > 0) --tec;
                }
                highest = limited && tec > highest ? tec : highest;
                if (ms - lookMs < 100) continue;
                lookMs = ms;
                Change c = guard.look(ms, frames, errors);
                if (c == Change::None && ms - windowMs >= 1000) {
                    c = guard.window(ms, frames - windowFrames, errors - windowErrors);
                    windowFrames = frames;
                    windowErrors = errors;
                    windowMs = ms;
                }
                if (c != Change::None) start();
            }
            if (limited) TEST_ASSERT_LESS_THAN_UINT32(256, tec);
            else offWithout += tec >= 256;
        }
    }
    TEST_ASSERT_GREATER_THAN(20, offWithout);  // the contacts are bad enough to say something
    TEST_ASSERT_LESS_THAN_UINT32(240, highest);
}

void test_it_goes_back_only_on_a_quiet_bus() {
    Bus b;
    b.started().until(Change::Trouble, 9);
    TEST_ASSERT_EQUAL(0, b.until(Change::Back, 9));    // still 2 %
    TEST_ASSERT_EQUAL(0, b.until(Change::Back, 0, 0)); // nothing comes
    TEST_ASSERT_EQUAL(int(Change::None), int(b.second(1)));  // now and then an error is allowed
    TEST_ASSERT_EQUAL(int(Change::Back), int(b.second(1)));
}

void test_the_bitrate_detection() {
    // Clean frames at the start: another node acknowledges, or the ECU is alone.
    Bus b;
    b.guard.detected(b.t, false);
    TEST_ASSERT_FALSE(b.guard.listening());

    // In trouble: the same bitrate says nothing about the contact, another one was the trouble.
    b.until(Change::Trouble, 100, 0);
    b.guard.detected(b.t, false);
    TEST_ASSERT_TRUE(b.guard.trouble());
    TEST_ASSERT_EQUAL_UINT32(2000, b.guard.waitLeftMs(b.t));
    b.guard.detected(b.t, true);
    TEST_ASSERT_FALSE(b.guard.listening());
}

void test_listen_only_by_choice_does_not_wait() {
    Bus b(/*acknowledges=*/false);
    b.started();
    for (int i = 0; i < 6; ++i) {
        TEST_ASSERT_EQUAL(5, b.until(Change::Trouble, 9));
        TEST_ASSERT_EQUAL_UINT32(0, b.guard.waitLeftMs(b.t));
        TEST_ASSERT_EQUAL(2, b.until(Change::Back, 0));
    }
}

void test_across_the_wrap_of_millis() {
    Bus b(true, 0xFFFFFFFFu - 9000);
    b.started();
    TEST_ASSERT_EQUAL(5, b.until(Change::Trouble, 9));
    TEST_ASSERT_EQUAL(2, b.until(Change::Back, 0));
    TEST_ASSERT_EQUAL(5, b.until(Change::Trouble, 9));
    TEST_ASSERT_EQUAL(10, b.until(Change::Back, 0));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_it_listens_until_the_first_quiet_second);
    RUN_TEST(test_a_wrong_bitrate_is_seen_in_a_second);
    RUN_TEST(test_another_bitrate_on_a_silent_bus_listens_first);
    RUN_TEST(test_the_second_without_a_good_frame_starts_at_the_last_one);
    RUN_TEST(test_a_line_that_moves_without_a_frame_or_an_error);
    RUN_TEST(test_errors_between_good_frames_make_it_listen_too);
    RUN_TEST(test_it_listens_in_trouble_before_it_ever_acknowledged);
    RUN_TEST(test_what_a_bus_that_works_shows_is_not_enough);
    RUN_TEST(test_it_waits_longer_each_time);
    RUN_TEST(test_alone_with_the_ecu_it_does_not_wait_long);
    RUN_TEST(test_many_errors_at_once_are_a_pause_first);
    RUN_TEST(test_the_ecu_does_not_go_bus_off);
    RUN_TEST(test_it_goes_back_only_on_a_quiet_bus);
    RUN_TEST(test_the_bitrate_detection);
    RUN_TEST(test_listen_only_by_choice_does_not_wait);
    RUN_TEST(test_across_the_wrap_of_millis);
    return UNITY_END();
}
