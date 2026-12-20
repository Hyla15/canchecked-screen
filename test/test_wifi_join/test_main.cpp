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

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_strongest_network_on_the_list);
    RUN_TEST(test_another_network_after_one_that_failed);
    RUN_TEST(test_no_tries_while_a_phone_is_on_the_own_wifi);
    return UNITY_END();
}
