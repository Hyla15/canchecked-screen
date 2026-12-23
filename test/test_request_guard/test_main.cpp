// Unit tests for the request guard of the web API (dashcore/request_guard.h): another website
// must not be able to read or change anything through the phone's browser, and another network
// than the dashboard's own only gets in with a code, while the page itself keeps working.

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

void test_own_names_pass() {
    TEST_ASSERT_TRUE(isOwnHost("192.168.4.1", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("192.168.4.1:80", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("192.168.4.1.", "mx5dash"));  // trailing dot: still the address
    TEST_ASSERT_TRUE(isOwnHost("mx5dash", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("mx5dash.local", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("MX5Dash.Local.", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost(" \tmx5dash.local:80 \t", "mx5dash"));
    TEST_ASSERT_TRUE(isOwnHost("", "mx5dash"));  // HTTP/1.0 without Host
}

void test_other_names_fail() {
    // DNS rebinding: another site's name pointed at the dashboard. Anybody can register a name
    // that starts with the dashboard's.
    for (const char* host : {"evil.example", "evil.example:80", "mx5dash.evil.com", "mx5dash.local.evil.com", "mx5dash.lan",
                             "mx5dash.fritz.box", "mx5dashx.local", "x-mx5dash.local", "other.local", ":80", ".", ".local",
                             "10.0.0.37", "192.168.4.2", "192.168.4", "192.168.4.1.evil.example", "0192.168.4.1", "[fe80::1]",
                             "[fe80::1]:80", "[::ffff:192.168.4.1]"}) {
        TEST_ASSERT_FALSE_MESSAGE(isOwnHost(host, "mx5dash"), host);
    }
    TEST_ASSERT_FALSE(isOwnHost("anything", ""));
    TEST_ASSERT_FALSE(isOwnHost(".local", ""));
}

void test_spaces_around_the_content_type() {
    TEST_ASSERT_TRUE(isApiContentType("\tapplication/json\t; charset=utf-8"));
}

constexpr uint32_t ip(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return a << 24 | b << 16 | c << 8 | d; }

void test_own_wifi_needs_both_ends() {
    TEST_ASSERT_TRUE(onOwnWifi(ip(192, 168, 4, 1), ip(192, 168, 4, 2)));
    TEST_ASSERT_TRUE(onOwnWifi(ip(192, 168, 4, 1), ip(192, 168, 4, 200)));
    // 192.168.4.1 reached from the home network; a phone there; no IPv4 at all.
    TEST_ASSERT_FALSE(onOwnWifi(ip(192, 168, 4, 1), ip(192, 168, 1, 20)));
    TEST_ASSERT_FALSE(onOwnWifi(ip(192, 168, 1, 57), ip(192, 168, 1, 20)));
    TEST_ASSERT_FALSE(onOwnWifi(ip(192, 168, 1, 57), ip(192, 168, 4, 2)));
    TEST_ASSERT_FALSE(onOwnWifi(0, 0));
    TEST_ASSERT_FALSE(onOwnWifi(ip(192, 168, 4, 1), 0));
}

void test_networks_that_share_the_own_addresses() {
    TEST_ASSERT_TRUE(overlapsOwnWifi(ip(192, 168, 4, 30), ip(255, 255, 255, 0)));
    TEST_ASSERT_TRUE(overlapsOwnWifi(ip(192, 168, 4, 200), ip(255, 255, 255, 128)));
    TEST_ASSERT_TRUE(overlapsOwnWifi(ip(192, 168, 0, 30), ip(255, 255, 0, 0)));  // holds 192.168.4.x
    TEST_ASSERT_TRUE(overlapsOwnWifi(ip(192, 168, 7, 30), ip(255, 255, 252, 0)));
    TEST_ASSERT_FALSE(overlapsOwnWifi(ip(192, 168, 1, 57), ip(255, 255, 255, 0)));
    TEST_ASSERT_FALSE(overlapsOwnWifi(ip(192, 168, 3, 57), ip(255, 255, 252, 0)));
    TEST_ASSERT_FALSE(overlapsOwnWifi(ip(172, 20, 10, 2), ip(255, 255, 255, 240)));
    TEST_ASSERT_FALSE(overlapsOwnWifi(0, 0));
}

void test_secrets_are_compared_whole() {
    TEST_ASSERT_TRUE(sameSecret("abcd", "abcd"));
    TEST_ASSERT_FALSE(sameSecret("abcx", "abcd"));
    TEST_ASSERT_FALSE(sameSecret("xbcd", "abcd"));
    TEST_ASSERT_FALSE(sameSecret("abc", "abcd"));
    TEST_ASSERT_FALSE(sameSecret("abcde", "abcd"));
    TEST_ASSERT_FALSE(sameSecret("", "abcd"));
    TEST_ASSERT_FALSE(sameSecret("", ""));  // no secret yet: nothing fits
}

WifiConfig wifi(bool open) {
    WifiConfig cfg;
    cfg.apPassword = "my own password";
    cfg.page = {open, "salt", "hash", 10, "devices"};
    return cfg;
}

ApiRequest get(const char* route, bool ownWifi) {
    ApiRequest r;
    r.ownWifi = ownWifi;
    r.route = route;
    r.host = ownWifi ? "192.168.4.1" : "mx5dash.fritz.box";
    return r;
}

ApiRequest put(const char* route, bool ownWifi) {
    ApiRequest r = get(route, ownWifi);
    r.change = true;
    r.contentType = "application/json";
    return r;
}

// As Sessions::check finds the code of a request (test_page_session).
ApiRequest withCode(ApiRequest r, CodeState code = CodeState::Right) {
    r.code = code;
    return r;
}

#define VERDICT(expected, ...) TEST_ASSERT_EQUAL(int(Verdict::expected), int(checkRequest(__VA_ARGS__)))

void test_own_wifi_needs_no_code() {
    for (const bool open : {false, true}) {
        const WifiConfig cfg = wifi(open);
        VERDICT(Allow, get("/api/info", true), cfg);
        VERDICT(Allow, put("/api/screen", true), cfg);
        VERDICT(Allow, put("/api/wifi", true), cfg);
        VERDICT(Allow, put("/api/update", true), cfg);
        VERDICT(Allow, withCode(get("/api/info", true), CodeState::Unknown), cfg);
    }
}

void test_own_wifi_refuses_other_websites() {
    const WifiConfig cfg = wifi(true);
    ApiRequest rebound = get("/api/info", true);
    rebound.host = "mx5dash.evil.com";
    VERDICT(WrongHost, rebound, cfg);  // also to read
    VERDICT(WrongHost, withCode(rebound), cfg);
    ApiRequest form = put("/api/screen", true);
    form.contentType = "text/plain";
    VERDICT(WrongType, form, cfg);
    form.contentType = "";
    VERDICT(WrongType, form, cfg);
}

void test_another_network_is_closed_until_opened() {
    const WifiConfig cfg = wifi(false);
    VERDICT(Closed, get("/api/info", false), cfg);
    VERDICT(Closed, withCode(get("/api/info", false)), cfg);
    VERDICT(Closed, put("/api/login", false), cfg);
    VERDICT(Closed, put("/api/wifi", false), cfg);
}

void test_another_network_needs_a_code() {
    const WifiConfig cfg = wifi(true);
    VERDICT(NeedsLogin, get("/api/info", false), cfg);  // also to read
    VERDICT(NeedsLogin, put("/api/screen", false), cfg);
    // Not the same as "log in": the page starts a session by itself, and asks again.
    VERDICT(NeedsSession, withCode(get("/api/info", false), CodeState::Unknown), cfg);
    VERDICT(NeedsSession, withCode(put("/api/screen", false), CodeState::Unknown), cfg);
    VERDICT(Repeated, withCode(get("/api/info", false), CodeState::Repeated), cfg);
    VERDICT(Repeated, withCode(put("/api/screen", false), CodeState::Repeated), cfg);
    VERDICT(Allow, withCode(get("/api/info", false)), cfg);
    VERDICT(Allow, withCode(put("/api/screen", false)), cfg);
    VERDICT(Allow, put("/api/login", false), cfg);
    VERDICT(Allow, put("/api/login/challenge", false), cfg);
    VERDICT(Allow, put("/api/session", false), cfg);
    VERDICT(NeedsLogin, get("/api/login", false), cfg);
    VERDICT(NeedsLogin, get("/api/login/challenge", false), cfg);
    VERDICT(NeedsLogin, get("/api/session", false), cfg);
    VERDICT(NeedsLogin, put("/api/login/x", false), cfg);
    for (const char* route : {"/api/login", "/api/login/challenge", "/api/session"}) {
        ApiRequest form = put(route, false);
        form.contentType = "text/plain";
        VERDICT(WrongType, form, cfg);
    }
}

void test_a_firmware_file_only_on_the_own_wifi() {
    const WifiConfig cfg = wifi(true);
    VERDICT(OwnWifiOnly, withCode(put("/api/update", false)), cfg);
    VERDICT(NeedsSession, withCode(put("/api/update", false), CodeState::Unknown), cfg);
    VERDICT(NeedsLogin, put("/api/update", false), cfg);  // the code first: says nothing more
    VERDICT(Allow, withCode(get("/api/update", false)), cfg);
    // From the internet, and back to the firmware that is on it already: from anywhere.
    VERDICT(Allow, withCode(put("/api/update/check", false)), cfg);
    VERDICT(Allow, withCode(put("/api/update/install", false)), cfg);
    VERDICT(Allow, withCode(put("/api/update/previous", false)), cfg);
    VERDICT(Allow, put("/api/update", true), cfg);
}

void test_logging_every_device_out_only_on_the_own_wifi() {
    const WifiConfig cfg = wifi(true);
    VERDICT(OwnWifiOnly, withCode(put("/api/wifi/logout", false)), cfg);
    VERDICT(NeedsLogin, put("/api/wifi/logout", false), cfg);
    VERDICT(Allow, put("/api/wifi/logout", true), cfg);
    TEST_ASSERT_TRUE(onlyOnOwnWifi(kLogOutRoute));
    TEST_ASSERT_TRUE(onlyOnOwnWifi(kFirmwareRoute));
    TEST_ASSERT_TRUE(onlyOnOwnWifi(kEraseRoute));
    for (const char* route : {"/api/wifi", "/api/wifi/join", "/api/update/install", "/api/login", "/api/wifi/logout/x"}) {
        TEST_ASSERT_FALSE(onlyOnOwnWifi(route));
    }
}

void test_without_a_storage_nothing_is_saved() {
    const WifiConfig cfg = wifi(true);
    const auto broken = [](ApiRequest r) {
        r.storage = false;
        return r;
    };
    for (const char* route : {"/api/screen", "/api/device", "/api/wifi", "/api/wifi/join", "/api/wifi/logout", "/api/profiles",
                              "/api/profiles/file", "/api/background/*", "/api/startup/custom", "/api/update/install"}) {
        VERDICT(NoStorage, broken(put(route, true)), cfg);
        VERDICT(Allow, broken(get(route, true)), cfg);
        VERDICT(Allow, put(route, true), cfg);
    }
    // Older firmware would format it.
    VERDICT(NoStorage, broken(put("/api/update/previous", true)), cfg);
    // To put it right, and what saves nothing.
    for (const char* route : {kEraseRoute, kFirmwareRoute, "/api/restart", "/api/time", "/api/page", "/api/login"}) {
        VERDICT(Allow, broken(put(route, true)), cfg);
    }
    // Who may ask goes first; and another network never erases it.
    VERDICT(NeedsLogin, broken(put("/api/screen", false)), cfg);
    VERDICT(OwnWifiOnly, broken(withCode(put(kEraseRoute, false))), cfg);
    VERDICT(Closed, broken(put(kEraseRoute, false)), WifiConfig{});  // the settings of such a start
}

bool needs(const std::string& json) { return wifiChangeNeedsOwnWifi(json.data(), json.size()); }

void test_passwords_and_the_way_back_in_only_on_the_own_wifi() {
    TEST_ASSERT_TRUE(needs(R"({"sta":{"enabled":true,"networks":[{"ssid":"Phone","password":"12345678"}]}})"));
    TEST_ASSERT_TRUE(needs(R"({"sta":{"networks":[{"ssid":"Home"},{"ssid":"Phone","password":""}]}})"));
    TEST_ASSERT_TRUE(needs(R"({"ap":{"password":"12345678"}})"));
    TEST_ASSERT_TRUE(needs(R"({"ap":{"minutes":20}})"));
    TEST_ASSERT_TRUE(needs(R"({"ap":{},"sta":{"enabled":false}})"));
    TEST_ASSERT_TRUE(needs(R"({"hostname":"other"})"));
    TEST_ASSERT_TRUE(needs(R"({"page":{"open":false}})"));
    TEST_ASSERT_TRUE(needs(R"({"pagePassword":"right","ap":{"password":"12345678"},"page":{}})"));
    // Choosing, turning off and forgetting networks that are saved already.
    TEST_ASSERT_FALSE(needs(R"({"sta":{"enabled":false}})"));
    TEST_ASSERT_FALSE(needs(R"({"sta":{"enabled":true,"networks":[{"ssid":"Home"},{"ssid":"Garage"}]}})"));
    TEST_ASSERT_FALSE(needs(R"({"sta":{"networks":[]}})"));
    TEST_ASSERT_FALSE(needs(R"({"sta":{"networks":[{"ssid":"Home","password":null},5,"x"]}})"));
    for (const char* none : {"", "[]", "{", "5", R"({"page":null,"ap":null,"hostname":null})"}) TEST_ASSERT_FALSE(needs(none));
}

void test_the_wifi_settings_on_another_network() {
    const WifiConfig cfg = wifi(true);
    VERDICT(Allow, withCode(put("/api/wifi", false)), cfg);
    VERDICT(NeedsLogin, put("/api/wifi", false), cfg);
    VERDICT(Allow, withCode(get("/api/wifi", false)), cfg);
    VERDICT(Allow, withCode(put("/api/wifi/scan", false)), cfg);
}

void test_five_wrong_passwords_pause_for_a_minute() {
    for (const uint32_t start : {0u, 5000u, 0xFFFFFF00u}) {  // also across the wrap of millis()
        LoginLimit limit;
        for (uint32_t i = 0; i < LoginLimit::kTries; ++i) {
            TEST_ASSERT_EQUAL_UINT32(0, limit.waitMs(start + i));
            limit.wrong(start + i);
        }
        const uint32_t last = start + LoginLimit::kTries - 1;
        TEST_ASSERT_EQUAL_UINT32(60000, limit.waitMs(last));
        TEST_ASSERT_EQUAL_UINT32(1, limit.waitMs(last + 59999));
        TEST_ASSERT_EQUAL_UINT32(0, limit.waitMs(last + 60000));
        limit.wrong(last + 60001);  // five new tries
        TEST_ASSERT_EQUAL_UINT32(0, limit.waitMs(last + 60002));
    }
}

void test_a_right_password_starts_the_count_again() {
    LoginLimit limit;
    for (int i = 0; i < 4; ++i) limit.wrong(10);
    limit.right();
    for (int i = 0; i < 4; ++i) limit.wrong(20);
    TEST_ASSERT_EQUAL_UINT32(0, limit.waitMs(21));
    limit.wrong(22);
    TEST_ASSERT_TRUE(limit.waitMs(23) > 0);
}

// The same text in test/js/page_security.test.mjs, for the mock server.
void test_the_policy_of_the_page() {
    TEST_ASSERT_EQUAL_STRING(
        "default-src 'none'; script-src 'self'; style-src 'self'; img-src data:; connect-src 'self' ws://192.168.4.1; "
        "base-uri 'none'; form-action 'none'; frame-ancestors 'none'",
        pagePolicy("192.168.4.1").c_str());
    TEST_ASSERT_TRUE(pagePolicy("mx5-dash.local:80").find("connect-src 'self' ws://mx5-dash.local:80;") != std::string::npos);
    // Nothing that a request can say adds to it.
    const std::string without = pagePolicy("");
    TEST_ASSERT_TRUE(without.find("connect-src 'self';") != std::string::npos);
    for (const char* host : {"a; script-src *", "a b", "[fe80::1]", "*", "a'", "a\r\nX: y", "a/b"}) {
        TEST_ASSERT_EQUAL_STRING(without.c_str(), pagePolicy(host).c_str());
    }
    TEST_ASSERT_EQUAL_STRING(without.c_str(), pagePolicy(std::string(101, 'a')).c_str());
}

// Reads `bytes` after every `ms` of waiting until it takes too long (or for `most` ms); how long that was.
uint32_t waitedFor(dash::ReadPace p, uint32_t ms, uint32_t bytes, uint32_t most) {
    uint32_t total = 0;
    while (total < most && p.goesOn()) {
        p.read(ms, bytes);
        total += ms;
    }
    return total;
}

void test_a_head_gets_five_seconds() {
    TEST_ASSERT_EQUAL(5000, waitedFor(dash::kHeadPace, 1000, 1, 60000));
    TEST_ASSERT_EQUAL(5000, waitedFor(dash::kHeadPace, 5000, 0, 60000));  // nothing at all
    // The rest of a file of 4 MB that was refused, at 100 KB/s.
    TEST_ASSERT_EQUAL(40000, waitedFor(dash::kHeadPace, 10, 1024, 40000));
}

void test_content_that_trickles_in_is_dropped() {
    TEST_ASSERT_EQUAL(30000, waitedFor(dash::kContentPace, 1000, 1, 600000));
    TEST_ASSERT_EQUAL(30000, waitedFor(dash::kContentPace, 5000, 0, 600000));
    // A phone far away, 1 KB/s; and one that stands still for 20 s now and then.
    TEST_ASSERT_EQUAL(600000, waitedFor(dash::kContentPace, 100, 100, 600000));
    TEST_ASSERT_EQUAL(600000, waitedFor(dash::kContentPace, 20000, 8192, 600000));
}

void test_only_the_waiting_for_a_request_counts() {
    dash::ReadPace p = dash::kHeadPace;
    p.read(4999, 300);
    TEST_ASSERT_TRUE(p.goesOn());
    p.begin();  // answered; the next one
    p.read(4999, 300);
    TEST_ASSERT_TRUE(p.goesOn());
    p.read(1, 300);
    TEST_ASSERT_FALSE(p.goesOn());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_content_types_of_the_page_pass);
    RUN_TEST(test_content_types_a_form_can_send_fail);
    RUN_TEST(test_spaces_around_the_content_type);
    RUN_TEST(test_own_names_pass);
    RUN_TEST(test_other_names_fail);
    RUN_TEST(test_own_wifi_needs_both_ends);
    RUN_TEST(test_networks_that_share_the_own_addresses);
    RUN_TEST(test_secrets_are_compared_whole);
    RUN_TEST(test_own_wifi_needs_no_code);
    RUN_TEST(test_own_wifi_refuses_other_websites);
    RUN_TEST(test_another_network_is_closed_until_opened);
    RUN_TEST(test_another_network_needs_a_code);
    RUN_TEST(test_a_firmware_file_only_on_the_own_wifi);
    RUN_TEST(test_logging_every_device_out_only_on_the_own_wifi);
    RUN_TEST(test_without_a_storage_nothing_is_saved);
    RUN_TEST(test_passwords_and_the_way_back_in_only_on_the_own_wifi);
    RUN_TEST(test_the_wifi_settings_on_another_network);
    RUN_TEST(test_five_wrong_passwords_pause_for_a_minute);
    RUN_TEST(test_a_right_password_starts_the_count_again);
    RUN_TEST(test_the_policy_of_the_page);
    RUN_TEST(test_a_head_gets_five_seconds);
    RUN_TEST(test_content_that_trickles_in_is_dropped);
    RUN_TEST(test_only_the_waiting_for_a_request_counts);
    return UNITY_END();
}
