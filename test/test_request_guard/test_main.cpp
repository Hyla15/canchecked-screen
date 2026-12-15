// Unit tests for the request guard of the web API (dashcore/request_guard.h): another
// website must not be able to change settings or install firmware through the phone's
// browser, while the page itself (by IP address or by name) keeps working.

#include <unity.h>

#include "dashcore/request_guard.h"

using namespace dash;

void setUp() {}
void tearDown() {}

void test_content_types_of_the_page_pass() {
    TEST_ASSERT_TRUE(isApiContentType("application/json"));
    TEST_ASSERT_TRUE(isApiContentType("application/json; charset=utf-8"));
    TEST_ASSERT_TRUE(isApiContentType("Application/JSON"));
    TEST_ASSERT_TRUE(isApiContentType(" application/octet-stream "));
}

void test_content_types_a_form_can_send_fail() {
    // What a cross-site form or a fetch without preflight can send.
    TEST_ASSERT_FALSE(isApiContentType(""));
    TEST_ASSERT_FALSE(isApiContentType("text/plain"));
    TEST_ASSERT_FALSE(isApiContentType("text/plain; charset=utf-8"));
    TEST_ASSERT_FALSE(isApiContentType("application/x-www-form-urlencoded"));
    TEST_ASSERT_FALSE(isApiContentType("multipart/form-data; boundary=----x"));
    // Look-alikes.
    TEST_ASSERT_FALSE(isApiContentType("application/jsonp"));
    TEST_ASSERT_FALSE(isApiContentType("text/plain; x=application/json"));
}

void test_addresses_pass() {
    TEST_ASSERT_TRUE(isOwnHost("192.168.4.1", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("192.168.4.1:80", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("10.0.0.37", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("[fe80::1]:80", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("", "mx5dash"));  // HTTP/1.0 without Host
}

void test_own_names_pass() {
    TEST_ASSERT_TRUE(isOwnHost("mx5dash", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("mx5dash.local", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("MX5Dash.Local.", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("mx5dash.fritz.box:80", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("mx5dash.lan", "mx5dash"));
}

void test_other_names_fail() {
    // DNS rebinding: another site's name pointed at the dashboard.
    TEST_ASSERT_FALSE(isOwnHost("evil.example", "mx5dash"));
    TEST_ASSERT_FALSE(isOwnHost("evil.example:80", "mx5dash"));
    TEST_ASSERT_FALSE(isOwnHost("mx5dashx.local", "mx5dash"));
    TEST_ASSERT_FALSE(isOwnHost("x-mx5dash.local", "mx5dash"));
    TEST_ASSERT_FALSE(isOwnHost("mx5dash.", "other"));
    TEST_ASSERT_FALSE(isOwnHost("anything", ""));
    TEST_ASSERT_FALSE(isOwnHost(":80", "mx5dash"));
}

void test_almost_addresses_are_names() {
    TEST_ASSERT_FALSE(isOwnHost("192.168.4", "mx5dash"));
    TEST_ASSERT_FALSE(isOwnHost("192.168.4.1.evil.example", "mx5dash"));
    TEST_ASSERT_FALSE(isOwnHost("192.168.4.256", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("1.2.3.4.", "mx5dash"));  // trailing dot: still the address
    TEST_ASSERT_FALSE(isOwnHost("0001.2.3.4", "mx5dash"));
}

void test_spaces_around_the_host() {
    TEST_ASSERT_TRUE(isOwnHost(" \tmx5dash.local \t", "mx5dash"));
    TEST_ASSERT_TRUE(isApiContentType("\tapplication/json\t; charset=utf-8"));
    TEST_ASSERT_FALSE(isOwnHost("[fe80::1", "mx5dash"));  // not closed
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_content_types_of_the_page_pass);
    RUN_TEST(test_content_types_a_form_can_send_fail);
    RUN_TEST(test_addresses_pass);
    RUN_TEST(test_own_names_pass);
    RUN_TEST(test_other_names_fail);
    RUN_TEST(test_almost_addresses_are_names);
    RUN_TEST(test_spaces_around_the_host);
    return UNITY_END();
}
