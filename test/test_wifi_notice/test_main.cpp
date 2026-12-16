// Native tests for a new Wi-Fi password: the short starts that ask for one
// (dashcore/short_starts.h), and what the screen shows (dashcore/wifi_notice.h).

#include <unity.h>

#include <cmath>
#include <string>
#include <vector>

#include <dashcore/short_starts.h>
#include <dashcore/wifi_notice.h>

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

using Shows = WifiNotice::Shows;

// The ignition as the firmware sees it: the count in flash, and how long each start lasted.
struct Car {
    uint32_t stored = 0;
    bool asks = false;

    void start(ResetCause cause, uint32_t onForMs) {
        stored = ShortStarts::countAfterReset(cause, stored);
        asks = ShortStarts::asks(cause, stored);
        if (onForMs >= ShortStarts::kShortMs) stored = 0;
    }
    void shortStarts(int n) {
        for (int i = 0; i < n; ++i) {
            start(ResetCause::PowerOn, 4000);
            TEST_ASSERT_FALSE(asks);
        }
    }
};

}  // namespace

void test_five_short_starts_and_then_one_that_stays() {
    Car car;
    car.shortStarts(5);
    car.start(ResetCause::PowerOn, 60000);
    TEST_ASSERT_TRUE(car.asks);
    car.start(ResetCause::PowerOn, 60000);  // and it is over
    TEST_ASSERT_FALSE(car.asks);
}

void test_four_are_not_enough_and_a_longer_one_starts_again() {
    Car car;
    car.shortStarts(4);
    car.start(ResetCause::PowerOn, 60000);
    TEST_ASSERT_FALSE(car.asks);
    car.shortStarts(3);
    car.start(ResetCause::PowerOn, 10000);
    TEST_ASSERT_FALSE(car.asks);
    car.shortStarts(5);
    car.start(ResetCause::PowerOn, 4000);
    TEST_ASSERT_TRUE(car.asks);
}

void test_only_a_start_after_the_power_was_off_counts() {
    for (const ResetCause other : {ResetCause::Software, ResetCause::Crash, ResetCause::Brownout,
                                   ResetCause::External, ResetCause::Other}) {
        Car car;
        for (int i = 0; i < 20; ++i) car.start(other, 1000);
        TEST_ASSERT_FALSE(car.asks);
        TEST_ASSERT_EQUAL_UINT32(0, car.stored);
        // In between they change nothing, and they never ask themselves.
        car.shortStarts(3);
        car.start(other, 1000);
        car.shortStarts(2);
        car.start(other, 1000);
        TEST_ASSERT_FALSE(car.asks);
        car.start(ResetCause::PowerOn, 1000);
        TEST_ASSERT_TRUE(car.asks);
        car.start(other, 60000);
        TEST_ASSERT_FALSE(car.asks);
    }
}

void test_the_count_fits_in_its_byte() {
    uint32_t n = 0;
    for (int i = 0; i < 1000; ++i) n = ShortStarts::countAfterReset(ResetCause::PowerOn, n);
    TEST_ASSERT_TRUE(n <= 255 && ShortStarts::asks(ResetCause::PowerOn, n));
}

void test_the_countdown_ends_in_a_new_password() {
    for (const uint32_t t : {0u, 7000u, 0xFFFFF000u}) {  // also across the wrap of millis()
        WifiNotice n;
        TEST_ASSERT_TRUE(n.update(t, false, 0) == Shows::Nothing);
        n.ask();
        TEST_ASSERT_TRUE(n.update(t + 100, false, 0) == Shows::Countdown);
        TEST_ASSERT_EQUAL_UINT32(30, n.secondsLeft(t + 100));
        TEST_ASSERT_EQUAL_UINT32(29, n.secondsLeft(t + 1100));
        TEST_ASSERT_TRUE(n.update(t + 30099, false, 0) == Shows::Countdown);
        TEST_ASSERT_EQUAL_UINT32(1, n.secondsLeft(t + 30099));
        TEST_ASSERT_EQUAL_UINT32(1, n.secondsLeft(t + 99999));
        TEST_ASSERT_FALSE(n.takeNewPassword());
        TEST_ASSERT_TRUE(n.update(t + 30100, false, 0) == Shows::Nothing);
        TEST_ASSERT_TRUE(n.takeNewPassword());
        TEST_ASSERT_FALSE(n.takeNewPassword());  // one
        TEST_ASSERT_TRUE(n.update(t + 30200, false, 1) == Shows::Password);
        TEST_ASSERT_FALSE(n.takeNewPassword());
    }
}

void test_the_engine_or_the_knob_stops_the_countdown() {
    WifiNotice engine;
    engine.ask();
    TEST_ASSERT_TRUE(engine.update(0, false, 0) == Shows::Countdown);
    TEST_ASSERT_TRUE(engine.update(5000, true, 0) == Shows::Nothing);
    TEST_ASSERT_TRUE(engine.update(6000, false, 0) == Shows::Nothing);  // not when it stalls either
    TEST_ASSERT_TRUE(engine.update(60000, false, 0) == Shows::Nothing);
    TEST_ASSERT_FALSE(engine.takeNewPassword());

    WifiNotice atOnce;  // it ran before the countdown could start
    atOnce.ask();
    TEST_ASSERT_TRUE(atOnce.update(0, true, 0) == Shows::Nothing);
    TEST_ASSERT_TRUE(atOnce.update(40000, false, 0) == Shows::Nothing);
    TEST_ASSERT_FALSE(atOnce.takeNewPassword());

    WifiNotice knob;
    TEST_ASSERT_FALSE(knob.dismiss());  // the click is for the page
    knob.ask();
    knob.update(0, false, 0);
    TEST_ASSERT_TRUE(knob.dismiss());
    TEST_ASSERT_FALSE(knob.dismiss());
    TEST_ASSERT_TRUE(knob.update(40000, false, 0) == Shows::Nothing);
    TEST_ASSERT_FALSE(knob.takeNewPassword());
}

void test_the_password_shows_until_a_phone_has_used_it() {
    WifiNotice n;
    TEST_ASSERT_TRUE(n.update(1000, false, 1) == Shows::Password);
    TEST_ASSERT_TRUE(n.update(2000, true, 1) == Shows::Nothing);  // the gauges first
    TEST_ASSERT_FALSE(n.dismiss());
    TEST_ASSERT_TRUE(n.update(3000, false, 1) == Shows::Password);
    TEST_ASSERT_TRUE(n.update(4000, false, 0) == Shows::Nothing);  // used

    TEST_ASSERT_TRUE(n.update(5000, false, 2) == Shows::Password);
    TEST_ASSERT_TRUE(n.dismiss());
    TEST_ASSERT_TRUE(n.update(6000, false, 2) == Shows::Nothing);
    TEST_ASSERT_TRUE(n.update(7000, false, 3) == Shows::Password);  // another one
    TEST_ASSERT_TRUE(n.update(7000 + WifiNotice::kPasswordMs - 1, false, 3) == Shows::Password);
    TEST_ASSERT_TRUE(n.update(7000 + WifiNotice::kPasswordMs, false, 3) == Shows::Nothing);
    TEST_ASSERT_TRUE(n.update(7001, false, 3) == Shows::Nothing);  // also when millis() has gone round
    // Ten minutes on the screen: driving does not count.
    const uint32_t hour = 60 * 60 * 1000;
    TEST_ASSERT_TRUE(n.update(hour, true, 4) == Shows::Nothing);
    TEST_ASSERT_TRUE(n.update(2 * hour, false, 4) == Shows::Password);
    TEST_ASSERT_TRUE(n.update(2 * hour + WifiNotice::kPasswordMs, false, 4) == Shows::Nothing);
}

void test_the_text_of_the_qr_code() {
    TEST_ASSERT_EQUAL_STRING("WIFI:T:WPA;S:MX5-Dash;P:abcdefgh23;;", wifiQrText("MX5-Dash", "abcdefgh23").c_str());
    TEST_ASSERT_EQUAL_STRING(R"(WIFI:T:WPA;S:a\;b\,c\:d\"e\\f;P:1\;2 34567;;)",
                             wifiQrText(R"(a;b,c:d"e\f)", "1;2 34567").c_str());
}

// On a round screen nothing may fall off the edge, on any screen nothing overlaps.
void test_everything_fits_on_the_screen() {
    for (const Viewport& vp : {Viewport(466, 466, true), Viewport(240, 240, true), Viewport(410, 502, false),
                               Viewport(320, 240, false)}) {
        const WifiNoticePlaces p = wifiNoticePlaces(vp);
        const std::vector<std::vector<Rect>> screens = {{p.title, p.qr, p.name, p.label, p.password},
                                                        {p.question, p.seconds, p.how, p.cancel}};
        for (const std::vector<Rect>& places : screens) {
            for (size_t i = 0; i < places.size(); ++i) {
                const Rect& r = places[i];
                TEST_ASSERT_TRUE(r.w >= vp.width() / 4 && r.h >= vp.height() / 25);
                TEST_ASSERT_TRUE(r.x >= 0 && r.y >= 0 && r.right() <= vp.width() && r.bottom() <= vp.height());
                if (i > 0) TEST_ASSERT_TRUE(places[i - 1].bottom() <= r.y);
                if (!vp.round()) continue;
                for (const float x : {float(r.x), float(r.right())}) {
                    for (const float y : {float(r.y), float(r.bottom())}) {
                        TEST_ASSERT_TRUE(std::hypot(x - vp.cx(), y - vp.cy()) <= vp.radius());
                    }
                }
            }
        }
        TEST_ASSERT_EQUAL(p.qr.w, p.qr.h);
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_five_short_starts_and_then_one_that_stays);
    RUN_TEST(test_four_are_not_enough_and_a_longer_one_starts_again);
    RUN_TEST(test_only_a_start_after_the_power_was_off_counts);
    RUN_TEST(test_the_count_fits_in_its_byte);
    RUN_TEST(test_the_countdown_ends_in_a_new_password);
    RUN_TEST(test_the_engine_or_the_knob_stops_the_countdown);
    RUN_TEST(test_the_password_shows_until_a_phone_has_used_it);
    RUN_TEST(test_the_text_of_the_qr_code);
    RUN_TEST(test_everything_fits_on_the_screen);
    return UNITY_END();
}
