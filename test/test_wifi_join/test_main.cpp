// Native tests for joining a home network or hotspot: which one, and when.

#include <unity.h>

#include <string>
#include <vector>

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

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_strongest_network_on_the_list);
    RUN_TEST(test_another_network_after_one_that_failed);
    RUN_TEST(test_no_tries_while_a_phone_is_on_the_own_wifi);
    RUN_TEST(test_the_first_failures_are_tried_again_quickly);
    RUN_TEST(test_a_network_that_is_not_there_is_not_tried_quickly);
    RUN_TEST(test_the_own_wifi_starts_where_the_home_network_was);
    return UNITY_END();
}
