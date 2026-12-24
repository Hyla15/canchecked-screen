// Native tests for joining a home network or hotspot: which one, and when.

#include <unity.h>

#include <string>
#include <vector>

#include <dashcore/router_watch.h>
#include <dashcore/wifi_join.h>

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

const std::vector<WifiNetwork> kKnown = {{"Home", "home-pass-1"}, {"Phone", "hotspot-pass"}, {"Garage", "garage-pass"}};

std::string chosen(const std::vector<SeenNetwork>& seen, const std::string& failed = "") {
    const WifiNetwork* n = chooseNetwork(kKnown, seen, failed);
    return n == nullptr ? "none" : n->ssid;
}

}  // namespace

void test_the_strongest_network_on_the_list() {
    TEST_ASSERT_EQUAL_STRING("none", chosen({}).c_str());
    TEST_ASSERT_EQUAL_STRING("none", chosen({{"Neighbour", -30}, {"home", -30}}).c_str());
    TEST_ASSERT_EQUAL_STRING("Phone", chosen({{"Neighbour", -30}, {"Home", -70}, {"Phone", -50}}).c_str());
    TEST_ASSERT_EQUAL_STRING("Home", chosen({{"Home", -49}, {"Phone", -50}}).c_str());
    TEST_ASSERT_EQUAL_STRING("Garage", chosen({{"Garage", -128}}).c_str());
    // A name that is seen twice (several access points) counts as its strongest.
    TEST_ASSERT_EQUAL_STRING("Home", chosen({{"Home", -80}, {"Phone", -50}, {"Home", -40}}).c_str());
}

void test_another_network_after_one_that_failed() {
    TEST_ASSERT_EQUAL_STRING("Phone", chosen({{"Home", -40}, {"Phone", -80}}, "Home").c_str());
    TEST_ASSERT_EQUAL_STRING("Home", chosen({{"Home", -40}, {"Neighbour", -20}}, "Home").c_str());
    TEST_ASSERT_EQUAL_STRING("Home", chosen({{"Home", -40}, {"Phone", -80}}, "Garage").c_str());
}

void test_no_tries_while_a_phone_is_on_the_own_wifi() {
    TEST_ASSERT_FALSE(mayJoinNow(999, 1000, 0, false));
    TEST_ASSERT_TRUE(mayJoinNow(1000, 1000, 0, false));
    TEST_ASSERT_FALSE(mayJoinNow(1000, 1000, 1, false));
    TEST_ASSERT_FALSE(mayJoinNow(600000, 1000, 2, false));
    TEST_ASSERT_TRUE(mayJoinNow(1000, 1000, 2, true));
    TEST_ASSERT_FALSE(mayJoinNow(999, 1000, 0, true));
    TEST_ASSERT_TRUE(mayJoinNow(5, 0xFFFFFFF0u, 0, false));  // millis() starts again
}

// 17 restarts with the router in sight (2026-12-23): the first try failed in 4 of them (reasons 2, 4 and 200), and the
// dashboard then waited 20 s although the next one worked.
void test_the_first_failures_are_tried_again_quickly() {
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(1000, joinAgainAfterMs(1, true));
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(2000, joinAgainAfterMs(2, true));
    uint32_t all = 0;
    for (unsigned n = 1; n <= 3; ++n) all += joinAgainAfterMs(n, true);
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(6000, all);
    TEST_ASSERT_LESS_OR_EQUAL_UINT32(8000, joinAgainAfterMs(4, true));  // 1 of 210 resets needed a fifth try, and took 44.9 s
    TEST_ASSERT_EQUAL_UINT32(kJoinAgainMs, joinAgainAfterMs(5, true));
    TEST_ASSERT_EQUAL_UINT32(kJoinAgainMs, joinAgainAfterMs(99, true));
}

// Every try listens on other channels, which a phone on the own Wi-Fi notices: not for a network that is not there.
void test_a_network_that_is_not_there_is_not_tried_quickly() {
    for (unsigned n = 0; n <= 5; ++n) TEST_ASSERT_EQUAL_UINT32(kJoinAgainMs, joinAgainAfterMs(n, false));
}

void test_the_own_wifi_starts_where_the_home_network_was() {
    TEST_ASSERT_EQUAL_UINT8(6, ownWifiChannel(6));
    TEST_ASSERT_EQUAL_UINT8(11, ownWifiChannel(11));
    for (const unsigned bad : {0u, 12u, 13u, 36u, 255u}) TEST_ASSERT_EQUAL_UINT8(1, ownWifiChannel(bad));
}

// What the watch does in `seconds`, looked at ten times a second, for a router that answers or not. "F" forget and ask, "a" ask
// again, "L" lost.
std::string watched(RouterWatch& watch, uint32_t& now, uint32_t seconds, bool answers) {
    std::string out;
    bool known = false;
    for (uint32_t i = 0; i < seconds * 10; ++i, now += 100) {
        switch (watch.next(now, [&] { return known; })) {
            case RouterWatch::Do::Forget: out += 'F'; known = answers; break;
            case RouterWatch::Do::Ask: out += 'a'; known = answers; break;
            case RouterWatch::Do::Lost: out += 'L'; break;
            case RouterWatch::Do::Nothing: break;
        }
    }
    return out;
}

void test_a_router_that_answers_is_asked_once_a_minute() {
    for (const uint32_t start : {5u, uint32_t(0) - 90000u}) {  // also when millis() goes round
        uint32_t now = start;
        RouterWatch watch;
        watch.joined(now);
        TEST_ASSERT_EQUAL_STRING("", watched(watch, now, 59, true).c_str());
        TEST_ASSERT_EQUAL_STRING("FFFFF", watched(watch, now, 306, true).c_str());
    }
}

void test_a_router_that_does_not_know_the_dashboard_any_more_is_lost() {
    uint32_t now = 1000;
    RouterWatch watch;
    watch.joined(now);
    TEST_ASSERT_EQUAL_STRING("F", watched(watch, now, 70, true).c_str());
    TEST_ASSERT_EQUAL_STRING("FaaaaaaaaaL", watched(watch, now, 65, false).c_str());
    // A few answers that got lost are no reason.
    watch.joined(now);
    TEST_ASSERT_EQUAL_STRING("F", watched(watch, now, 65, true).c_str());
    TEST_ASSERT_EQUAL_STRING("Faaa", watched(watch, now, 60, false).c_str());
    TEST_ASSERT_EQUAL_STRING("a", watched(watch, now, 30, true).c_str());
}

void test_a_router_that_never_answers_is_left_alone() {
    uint32_t now = 1000;
    RouterWatch watch;
    watch.joined(now);
    const std::string all = watched(watch, now, 600, false);
    TEST_ASSERT_TRUE(all.find('L') == std::string::npos);
    TEST_ASSERT_TRUE(all.find("Faaaaaaaaa") == 0);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_strongest_network_on_the_list);
    RUN_TEST(test_another_network_after_one_that_failed);
    RUN_TEST(test_no_tries_while_a_phone_is_on_the_own_wifi);
    RUN_TEST(test_the_first_failures_are_tried_again_quickly);
    RUN_TEST(test_a_network_that_is_not_there_is_not_tried_quickly);
    RUN_TEST(test_the_own_wifi_starts_where_the_home_network_was);
    RUN_TEST(test_a_router_that_answers_is_asked_once_a_minute);
    RUN_TEST(test_a_router_that_does_not_know_the_dashboard_any_more_is_lost);
    RUN_TEST(test_a_router_that_never_answers_is_left_alone);
    return UNITY_END();
}
