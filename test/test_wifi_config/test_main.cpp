// Native tests for the Wi-Fi settings (/config/wifi.json and changes from the web page).

#include <unity.h>

#include <string>

#include <dashcore/wifi_config.h>

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

bool apply(WifiConfig& cfg, const std::string& json, std::string& err) {
    return applyWifiChange(cfg, json.data(), json.size(), err);
}

}  // namespace

void test_defaults_are_valid() {
    WifiConfig cfg;
    TEST_ASSERT_EQUAL_STRING("", checkWifiConfig(cfg).c_str());
    TEST_ASSERT_EQUAL_STRING("MX5-Dash", cfg.apSsid.c_str());
    TEST_ASSERT_FALSE(cfg.staEnabled);
    TEST_ASSERT_EQUAL(int(ApMode::Always), int(cfg.apMode));
}

void test_round_trip() {
    WifiConfig cfg;
    cfg.apSsid = "Dash";
    cfg.apPassword = "secret-ap-pass";
    cfg.apMode = ApMode::Timeout;
    cfg.apMinutes = 15;
    cfg.staEnabled = true;
    cfg.staSsid = "Phone hotspot";
    cfg.staPassword = "hotspot-pass";
    const std::string text = serializeWifiConfig(cfg);
    WifiConfig back;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseWifiConfig(text.data(), text.size(), back, err), err.c_str());
    TEST_ASSERT_EQUAL_STRING("Dash", back.apSsid.c_str());
    TEST_ASSERT_EQUAL_STRING("secret-ap-pass", back.apPassword.c_str());
    TEST_ASSERT_EQUAL(int(ApMode::Timeout), int(back.apMode));
    TEST_ASSERT_EQUAL(15, back.apMinutes);
    TEST_ASSERT_TRUE(back.staEnabled);
    TEST_ASSERT_EQUAL_STRING("Phone hotspot", back.staSsid.c_str());
    TEST_ASSERT_EQUAL_STRING("hotspot-pass", back.staPassword.c_str());
}

void test_bad_file_is_refused() {
    WifiConfig cfg;
    std::string err;
    const std::string shortPass = R"({"ap":{"password":"short"}})";
    TEST_ASSERT_FALSE(parseWifiConfig(shortPass.data(), shortPass.size(), cfg, err));
    const std::string future = R"({"schema":5})";
    TEST_ASSERT_FALSE(parseWifiConfig(future.data(), future.size(), cfg, err));
    const std::string broken = R"({"ap":)";
    TEST_ASSERT_FALSE(parseWifiConfig(broken.data(), broken.size(), cfg, err));
}

void test_change_keeps_passwords_that_are_left_out() {
    WifiConfig cfg;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(apply(cfg, R"({"sta":{"enabled":true,"ssid":"Home","password":"home-pass-1"}})", err), err.c_str());
    TEST_ASSERT_EQUAL_STRING("home-pass-1", cfg.staPassword.c_str());

    // Same network, no password field: the password stays.
    TEST_ASSERT_TRUE(apply(cfg, R"({"sta":{"enabled":false,"ssid":"Home"}})", err));
    TEST_ASSERT_FALSE(cfg.staEnabled);
    TEST_ASSERT_EQUAL_STRING("home-pass-1", cfg.staPassword.c_str());

    // Another network without a password: the old password is not reused.
    TEST_ASSERT_TRUE(apply(cfg, R"({"sta":{"ssid":"Open cafe"}})", err));
    TEST_ASSERT_EQUAL_STRING("", cfg.staPassword.c_str());

    // The access point password stays when only the mode changes.
    TEST_ASSERT_TRUE(apply(cfg, R"({"ap":{"mode":"timeout","minutes":5}})", err));
    TEST_ASSERT_EQUAL_STRING(kDefaultApPassword, cfg.apPassword.c_str());
    TEST_ASSERT_EQUAL(int(ApMode::Timeout), int(cfg.apMode));
    TEST_ASSERT_EQUAL(5, cfg.apMinutes);
}

void test_change_is_checked_and_atomic() {
    WifiConfig cfg;
    std::string err;
    TEST_ASSERT_FALSE(apply(cfg, R"({"ap":{"ssid":"New","password":"1234567"}})", err));
    TEST_ASSERT_TRUE(err.find("8 to 63") != std::string::npos);
    TEST_ASSERT_EQUAL_STRING("MX5-Dash", cfg.apSsid.c_str());  // nothing changed

    TEST_ASSERT_FALSE(apply(cfg, R"({"sta":{"enabled":true}})", err));  // no network name
    TEST_ASSERT_FALSE(cfg.staEnabled);
    TEST_ASSERT_FALSE(apply(cfg, R"({"sta":{"ssid":"Home","password":"short"}})", err));
    TEST_ASSERT_FALSE(apply(cfg, R"({"ap":{"mode":"sometimes"}})", err));
    TEST_ASSERT_FALSE(apply(cfg, R"({"ap":{"minutes":0}})", err));
    TEST_ASSERT_FALSE(apply(cfg, R"([1,2])", err));
    TEST_ASSERT_FALSE(apply(cfg, R"({"ap":{"ssid":"123456789012345678901234567890123"}})", err));
    TEST_ASSERT_EQUAL_STRING("", checkWifiConfig(cfg).c_str());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_defaults_are_valid);
    RUN_TEST(test_round_trip);
    RUN_TEST(test_bad_file_is_refused);
    RUN_TEST(test_change_keeps_passwords_that_are_left_out);
    RUN_TEST(test_change_is_checked_and_atomic);
    return UNITY_END();
}
