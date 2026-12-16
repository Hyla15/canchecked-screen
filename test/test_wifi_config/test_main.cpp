// Native tests for the Wi-Fi settings (/config/wifi.json and changes from the web page).

#include <unity.h>

#include <cstring>
#include <string>

#include <dashcore/wifi_config.h>

using namespace dash;

void setUp() {}
void tearDown() {}

namespace {

// What the firmware does with PBKDF2 and random numbers (src/net/page_password.cpp).
int passwordsMade = 0;
bool fakePassword(const std::string& password, PageAccess& out) {
    if (password == "cannot save") return false;
    out.salt = "5a17";
    out.hash = "hash of " + password;
    out.rounds = 7;
    out.key = "key " + std::to_string(++passwordsMade);
    return true;
}

bool apply(WifiConfig& cfg, const std::string& json, std::string& err) {
    return applyWifiChange(cfg, json.data(), json.size(), fakePassword, err);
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

void test_every_rule_has_its_message() {
    const auto problem = [](void (*change)(WifiConfig&)) {
        WifiConfig cfg;
        change(cfg);
        return checkWifiConfig(cfg);
    };
    const std::string name = "The dashboard's network name must be 1 to 32 characters.";
    TEST_ASSERT_EQUAL_STRING(name.c_str(), problem([](WifiConfig& c) { c.apSsid = ""; }).c_str());
    TEST_ASSERT_EQUAL_STRING(name.c_str(), problem([](WifiConfig& c) { c.apSsid = std::string(33, 'a'); }).c_str());
    TEST_ASSERT_EQUAL_STRING(name.c_str(), problem([](WifiConfig& c) { c.apSsid = "a\tb"; }).c_str());
    const std::string pass = "The dashboard's Wi-Fi password must be 8 to 63 characters.";
    TEST_ASSERT_EQUAL_STRING(pass.c_str(), problem([](WifiConfig& c) { c.apPassword = "1234567"; }).c_str());
    TEST_ASSERT_EQUAL_STRING(pass.c_str(), problem([](WifiConfig& c) { c.apPassword = std::string(64, 'a'); }).c_str());
    const std::string minutes = "The access point time must be 1 to 240 minutes.";
    TEST_ASSERT_EQUAL_STRING(minutes.c_str(), problem([](WifiConfig& c) { c.apMinutes = 0; }).c_str());
    TEST_ASSERT_EQUAL_STRING(minutes.c_str(), problem([](WifiConfig& c) { c.apMinutes = 241; }).c_str());
    TEST_ASSERT_EQUAL_STRING("Enter the name of the network to join (up to 32 characters).",
                             problem([](WifiConfig& c) { c.staEnabled = true; }).c_str());
    TEST_ASSERT_EQUAL_STRING("The network name can have at most 32 characters.",
                             problem([](WifiConfig& c) { c.staSsid = std::string(33, 'a'); }).c_str());
    TEST_ASSERT_EQUAL_STRING("The network password can have at most 64 characters.",
                             problem([](WifiConfig& c) { c.staPassword = std::string(65, 'a'); }).c_str());
    TEST_ASSERT_EQUAL_STRING("A Wi-Fi password has at least 8 characters (leave it empty for an open network).",
                             problem([](WifiConfig& c) { c.staPassword = "1234567"; }).c_str());
    const std::string host = "The host name may only use a-z, 0-9 and '-' (up to 32 characters).";
    for (const char* bad : {"", "-dash", "dash-", "Dash", "my dash", "dash.local", "dash_1",
                            "a23456789012345678901234567890123"}) {
        WifiConfig cfg;
        cfg.hostname = bad;
        TEST_ASSERT_EQUAL_STRING_MESSAGE(host.c_str(), checkWifiConfig(cfg).c_str(), bad);
    }
    TEST_ASSERT_EQUAL_STRING("", problem([](WifiConfig& c) { c.hostname = "mx5-dash-2"; }).c_str());
}

void test_files_that_are_no_settings() {
    WifiConfig cfg;
    cfg.apSsid = "Mine";
    std::string err;
    const auto parse = [&](const std::string& json) { return parseWifiConfig(json.data(), json.size(), cfg, err); };
    TEST_ASSERT_FALSE(parse("{\"ap\":"));
    TEST_ASSERT_EQUAL_STRING("wifi.json: IncompleteInput", err.c_str());
    TEST_ASSERT_FALSE(parse("[]"));
    TEST_ASSERT_EQUAL_STRING("wifi.json: not a JSON object", err.c_str());
    TEST_ASSERT_FALSE(parse(R"({"schema":5})"));
    TEST_ASSERT_EQUAL_STRING("wifi.json was written by newer firmware (schema 5)", err.c_str());
    TEST_ASSERT_FALSE(parse(R"({"ap":{"minutes":0}})"));
    TEST_ASSERT_EQUAL_STRING("wifi.json: The access point time must be 1 to 240 minutes.", err.c_str());
    TEST_ASSERT_EQUAL_STRING("Mine", cfg.apSsid.c_str());  // untouched
    // Fields of another type keep their defaults.
    TEST_ASSERT_TRUE(parse(R"({"ap":{"ssid":5,"mode":"sometimes","minutes":"x"},"sta":{"enabled":"yes"},"hostname":null})"));
    const WifiConfig defaults;
    TEST_ASSERT_EQUAL_STRING(serializeWifiConfig(defaults).c_str(), serializeWifiConfig(cfg).c_str());
}

void test_changes_that_are_refused() {
    WifiConfig cfg;
    const std::string before = serializeWifiConfig(cfg);
    std::string err;
    const char* const kinds[][2] = {
        {"", "The settings could not be read."},
        {"[1]", "The settings could not be read."},
        {R"({"ap":{"mode":"sometimes"}})", "Unknown access point mode."},
        {R"({"ap":{"mode":1}})", "Unknown access point mode."},
        {R"({"ap":{"minutes":"10"}})", "The access point time must be a number of minutes."},
        {R"({"ap":{"minutes":-5}})", "The access point time must be 1 to 240 minutes."},
        {R"({"ap":{"minutes":65537}})", "The access point time must be 1 to 240 minutes."},
    };
    for (const auto& k : kinds) {
        TEST_ASSERT_FALSE_MESSAGE(apply(cfg, k[0], err), k[0]);
        TEST_ASSERT_EQUAL_STRING(k[1], err.c_str());
        TEST_ASSERT_EQUAL_STRING(before.c_str(), serializeWifiConfig(cfg).c_str());
    }
}

void test_page_on_other_networks_needs_a_password() {
    WifiConfig cfg;
    std::string err;
    TEST_ASSERT_FALSE(cfg.page.open);
    TEST_ASSERT_FALSE(apply(cfg, R"({"page":{"open":true}})", err));
    TEST_ASSERT_EQUAL_STRING("Choose a password for the page before you open it on another network.", err.c_str());
    for (const char* password : {"1234567", "12345678901234567890123456789012345678901234567890123456789012345"}) {
        const std::string json = std::string(R"({"page":{"open":true,"password":")") + password + "\"}}";
        TEST_ASSERT_FALSE(apply(cfg, json, err));
        TEST_ASSERT_EQUAL_STRING("The password for the page must be 8 to 64 characters.", err.c_str());
    }
    TEST_ASSERT_FALSE(apply(cfg, R"({"page":{"open":true,"password":"cannot save"}})", err));
    TEST_ASSERT_EQUAL_STRING("The password could not be saved.", err.c_str());
    TEST_ASSERT_FALSE(cfg.page.open);

    TEST_ASSERT_TRUE_MESSAGE(apply(cfg, R"({"page":{"open":true,"password":"garage door"}})", err), err.c_str());
    TEST_ASSERT_TRUE(cfg.page.open);
    const std::string key = cfg.page.key;
    // Off and on again: the same password, and who logged in stays logged in.
    TEST_ASSERT_TRUE(apply(cfg, R"({"page":{"open":false}})", err));
    TEST_ASSERT_TRUE(apply(cfg, R"({"page":{"open":true,"password":""}})", err));
    TEST_ASSERT_EQUAL_STRING(key.c_str(), cfg.page.key.c_str());
    // A new password: another key, so everybody has to log in again.
    TEST_ASSERT_TRUE(apply(cfg, R"({"page":{"password":"another one"}})", err));
    TEST_ASSERT_TRUE(cfg.page.open);
    TEST_ASSERT_TRUE(key != cfg.page.key);
}

void test_page_stays_closed_on_a_network_without_password() {
    const std::string refused = "The page cannot be open on a network without a Wi-Fi password: anybody can join it.";
    WifiConfig cfg;
    std::string err;
    TEST_ASSERT_TRUE(apply(cfg, R"({"sta":{"enabled":true,"ssid":"Open cafe"}})", err));
    TEST_ASSERT_FALSE(apply(cfg, R"({"page":{"open":true,"password":"garage door"}})", err));
    TEST_ASSERT_EQUAL_STRING(refused.c_str(), err.c_str());
    TEST_ASSERT_TRUE(apply(cfg, R"({"sta":{"ssid":"Home","password":"home-pass-1"},"page":{"open":true,"password":"garage door"}})", err));
    TEST_ASSERT_FALSE(apply(cfg, R"({"sta":{"ssid":"Open cafe"}})", err));
    TEST_ASSERT_EQUAL_STRING(refused.c_str(), err.c_str());
    TEST_ASSERT_EQUAL_STRING("Home", cfg.staSsid.c_str());
}

void test_the_name_on_the_network_is_kept() {
    WifiConfig cfg;
    std::string err;
    TEST_ASSERT_TRUE(apply(cfg, R"({"ap":{"minutes":20},"hostname":"blue-mx5"})", err));
    TEST_ASSERT_EQUAL_STRING("blue-mx5", cfg.hostname.c_str());
    TEST_ASSERT_TRUE(apply(cfg, R"({"ap":{"minutes":30}})", err));
    TEST_ASSERT_EQUAL_STRING("blue-mx5", cfg.hostname.c_str());
    TEST_ASSERT_FALSE(apply(cfg, R"({"hostname":"not a name"})", err));
    TEST_ASSERT_EQUAL_STRING("blue-mx5", cfg.hostname.c_str());
}

void test_page_access_in_the_file() {
    WifiConfig cfg;
    std::string err;
    TEST_ASSERT_TRUE(apply(cfg, R"({"page":{"open":true,"password":"garage door"}})", err));
    const std::string text = serializeWifiConfig(cfg);
    WifiConfig back;
    TEST_ASSERT_TRUE_MESSAGE(parseWifiConfig(text.data(), text.size(), back, err), err.c_str());
    TEST_ASSERT_TRUE(back.page == cfg.page);
    TEST_ASSERT_TRUE(back.page != WifiConfig{}.page);

    // A file of older firmware has none of it, and a damaged one never opens the page or
    // brings the default Wi-Fi password back.
    const char* const closed[] = {
        R"({"ap":{"password":"my own password"}})",
        R"({"ap":{"password":"my own password"},"page":{"open":true}})",
        R"({"ap":{"password":"my own password"},"page":{"open":true,"salt":"aa","hash":"bb","rounds":5}})",
        R"({"ap":{"password":"my own password"},"page":{"open":true,"salt":"aa","key":"bb","rounds":5}})",
        R"({"ap":{"password":"my own password"},"sta":{"enabled":true,"ssid":"Open cafe"},"page":{"open":true,"salt":"aa","hash":"bb","key":"cc","rounds":5}})",
    };
    for (const char* json : closed) {
        TEST_ASSERT_TRUE_MESSAGE(parseWifiConfig(json, strlen(json), back, err), json);
        TEST_ASSERT_FALSE_MESSAGE(back.page.open, json);
        TEST_ASSERT_EQUAL_STRING("my own password", back.apPassword.c_str());
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_defaults_are_valid);
    RUN_TEST(test_round_trip);
    RUN_TEST(test_bad_file_is_refused);
    RUN_TEST(test_change_keeps_passwords_that_are_left_out);
    RUN_TEST(test_change_is_checked_and_atomic);
    RUN_TEST(test_every_rule_has_its_message);
    RUN_TEST(test_files_that_are_no_settings);
    RUN_TEST(test_changes_that_are_refused);
    RUN_TEST(test_page_on_other_networks_needs_a_password);
    RUN_TEST(test_page_stays_closed_on_a_network_without_password);
    RUN_TEST(test_the_name_on_the_network_is_kept);
    RUN_TEST(test_page_access_in_the_file);
    return UNITY_END();
}
