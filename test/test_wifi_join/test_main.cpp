// Native tests for joining a home network or hotspot: which one, when, and what the screen says.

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

constexpr uint32_t kShow = JoinNotice::kShowMs;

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

void test_the_address_shows_for_thirty_seconds() {
    JoinNotice n;
    TEST_ASSERT_FALSE(n.visible(0));
    n.joined("Sam\xE2\x80\x99s phone", "192.168.43.7", 1000);
    TEST_ASSERT_TRUE(n.visible(1000));
    TEST_ASSERT_FALSE(n.problem());
    TEST_ASSERT_EQUAL_STRING("http://192.168.43.7/", n.top().c_str());
    TEST_ASSERT_EQUAL_STRING("Sam's phone", n.bottom().c_str());
    TEST_ASSERT_TRUE(n.visible(1000 + kShow - 1));
    TEST_ASSERT_FALSE(n.visible(1000 + kShow));
    n.joined("Home", "10.0.0.7", 90000);
    TEST_ASSERT_TRUE(n.visible(90000));
    n.lost();  // the address is wrong now
    TEST_ASSERT_FALSE(n.visible(90001));
}

void test_a_reason_shows_once() {
    JoinNotice n;
    n.failed("Phone", JoinProblem::NotFound, 1000);
    TEST_ASSERT_TRUE(n.visible(1000));
    TEST_ASSERT_TRUE(n.problem());
    TEST_ASSERT_EQUAL_STRING("Network not found", n.top().c_str());
    TEST_ASSERT_EQUAL_STRING("Phone", n.bottom().c_str());
    n.failed("Phone", JoinProblem::NotFound, 21000);
    TEST_ASSERT_FALSE(n.visible(1000 + kShow));
    // The first refusal may be a weak signal; the next one is the password.
    n.failed("Phone", JoinProblem::Login, 50000);
    TEST_ASSERT_FALSE(n.visible(50000));
    n.failed("Phone", JoinProblem::Password, 70000);
    TEST_ASSERT_EQUAL_STRING("Check the password", n.top().c_str());
    TEST_ASSERT_TRUE(n.visible(70000));
    n.restart();  // somebody changed it
    TEST_ASSERT_FALSE(n.visible(70001));
    n.failed("Phone", JoinProblem::Password, 80000);
    TEST_ASSERT_TRUE(n.visible(80000));
}

void test_driving_away_is_not_a_problem() {
    JoinNotice n;
    n.joined("Home", "10.0.0.7", 1000);
    n.lost();
    for (JoinProblem why : {JoinProblem::NotFound, JoinProblem::Password, JoinProblem::NoAnswer,
                            JoinProblem::SameAddresses, JoinProblem::Other}) {
        n.failed("Home", why, 2000);
        TEST_ASSERT_FALSE(n.visible(2000));
    }
    n.joined("Phone", "192.168.43.7", 3000);
    TEST_ASSERT_TRUE(n.visible(3000));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_strongest_network_on_the_list);
    RUN_TEST(test_another_network_after_one_that_failed);
    RUN_TEST(test_no_tries_while_a_phone_is_on_the_own_wifi);
    RUN_TEST(test_the_address_shows_for_thirty_seconds);
    RUN_TEST(test_a_reason_shows_once);
    RUN_TEST(test_driving_away_is_not_a_problem);
    return UNITY_END();
}
