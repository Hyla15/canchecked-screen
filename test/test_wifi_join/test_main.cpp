// Native tests for joining a home network or hotspot: which one, and when.

#include <unity.h>

#include <algorithm>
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

// A network as the watch sees it, looked at ten times a second.
struct Watched {
    RouterWatch watch;
    uint32_t now;
    uint32_t received = 0xFFFFFFFE;  // goes round as well

    explicit Watched(uint32_t start) : now(start) { join(); }
    void join() { watch.joined(now, received); }

    // What it does in `seconds`: "a" asks, "L" lost. A question is answered when the router `answers`, and other packets come in
    // every `otherMs` (0: none).
    std::string run(uint32_t seconds, bool answers, uint32_t otherMs = 0) {
        std::string out;
        for (uint32_t ms = 0; ms < seconds * 1000; ms += 100, now += 100) {
            if (otherMs != 0 && ms % otherMs == 0) ++received;
            const RouterWatch::Do what = watch.next(now, received);
            if (what == RouterWatch::Do::Ask) {
                out += 'a';
                if (answers) ++received;
            }
            if (what == RouterWatch::Do::Lost) out += 'L';
        }
        return out;
    }
};

void test_a_quiet_network_is_asked_every_20_seconds() {
    for (const uint32_t start : {5u, uint32_t(0) - 90000u}) {  // also when millis() goes round
        Watched w(start);
        TEST_ASSERT_EQUAL_STRING("a", w.run(5, true).c_str());
        TEST_ASSERT_EQUAL_STRING("aaaaa", w.run(102, true).c_str());
        TEST_ASSERT_EQUAL_STRING("", w.run(600, true, 15000).c_str());  // something comes in by itself
    }
}

void test_a_router_that_forgot_the_dashboard_is_lost() {
    // Whenever it does that: also right after joining, before anything came in.
    for (const uint32_t after : {0u, 2u, 4u, 19u, 30u, 61u, 3600u}) {
        Watched w(1000);
        w.run(after, true);
        const std::string gone = w.run(33, false);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("aaaaaaaaaaL", gone.substr(0, 11).c_str(), std::to_string(after).c_str());
        w.join();
        w.run(10, true);
        TEST_ASSERT_EQUAL_STRING("aaaaaaaaaaL", w.run(33, false).substr(0, 11).c_str());  // and again
        w.join();
        TEST_ASSERT_EQUAL_STRING("aaaaaaaaaaL", w.run(60, false).substr(0, 11).c_str());  // right after joining, twice in a row
    }
}

void test_a_connection_that_works_is_never_dropped() {
    Watched w(1000);
    w.run(100, true);
    // The router is gone for an hour, but other devices on the network are there (a mesh, a separate access point).
    TEST_ASSERT_TRUE(w.run(3600, false, 9000).find('L') == std::string::npos);
    // A few answers that got lost.
    w.run(25, false);
    TEST_ASSERT_TRUE(w.run(60, true).find('L') == std::string::npos);
}

void test_a_router_that_never_answers_costs_the_connection_less_and_less() {
    Watched w(1000);
    unsigned lost = 0;
    uint32_t last = 0, longest = 0;
    for (uint32_t s = 0; s < 24 * 3600; ++s) {
        if (w.run(1, false).find('L') == std::string::npos) continue;
        longest = std::max(longest, s - last);
        last = s;
        ++lost;
        w.join();
    }
    TEST_ASSERT_UINT_WITHIN(5, 70, lost);  // in a day: 6 in the first 25 minutes, then every 21 minutes
    TEST_ASSERT_UINT_WITHIN(3, 1290, longest);
    // It answers after all: quick again from then on.
    w.run(1300, true);
    TEST_ASSERT_EQUAL_STRING("aaaaaaaaaaL", w.run(33, false).substr(0, 11).c_str());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_strongest_network_on_the_list);
    RUN_TEST(test_another_network_after_one_that_failed);
    RUN_TEST(test_no_tries_while_a_phone_is_on_the_own_wifi);
    RUN_TEST(test_the_first_failures_are_tried_again_quickly);
    RUN_TEST(test_a_network_that_is_not_there_is_not_tried_quickly);
    RUN_TEST(test_the_own_wifi_starts_where_the_home_network_was);
    RUN_TEST(test_a_quiet_network_is_asked_every_20_seconds);
    RUN_TEST(test_a_router_that_forgot_the_dashboard_is_lost);
    RUN_TEST(test_a_connection_that_works_is_never_dropped);
    RUN_TEST(test_a_router_that_never_answers_costs_the_connection_less_and_less);
    return UNITY_END();
}
