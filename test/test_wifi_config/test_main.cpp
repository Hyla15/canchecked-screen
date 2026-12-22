// Native tests for the Wi-Fi settings (/config/wifi.json and changes from the web page).

#include <unity.h>

#include <cstring>
#include <set>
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
    out.devices = "devices " + std::to_string(++passwordsMade);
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
    TEST_ASSERT_EQUAL(int(ApMode::Timeout), int(cfg.apMode));  // a new dashboard
    TEST_ASSERT_EQUAL(10, cfg.apMinutes);
}

// A dashboard that has a file keeps what it does, also when the file is from before the mode was in it.
void test_an_existing_file_keeps_its_mode() {
    WifiConfig cfg;
    std::string err;
    const auto parse = [&](const char* json) {
        TEST_ASSERT_TRUE_MESSAGE(parseWifiConfig(json, strlen(json), cfg, err), json);
        return cfg.apMode;
    };
    TEST_ASSERT_EQUAL(int(ApMode::Always), int(parse(R"({"schema":1,"ap":{"ssid":"Dash","password":"my own password"}})")));
    TEST_ASSERT_EQUAL(int(ApMode::Always), int(parse(R"({"schema":1})")));
    TEST_ASSERT_EQUAL(int(ApMode::Always), int(parse(R"({"ap":{"mode":"always","minutes":10}})")));
    TEST_ASSERT_EQUAL(int(ApMode::Timeout), int(parse(R"({"ap":{"mode":"timeout","minutes":3}})")));
    TEST_ASSERT_EQUAL(3, cfg.apMinutes);
    // And it stays that way when something else is saved.
    TEST_ASSERT_EQUAL(int(ApMode::Always), int(parse(R"({"ap":{"password":"my own password"}})")));
    TEST_ASSERT_TRUE(apply(cfg, R"({"hostname":"blue-mx5"})", err));
    const std::string text = serializeWifiConfig(cfg);
    TEST_ASSERT_EQUAL(int(ApMode::Always), int(parse(text.c_str())));
}

void test_round_trip() {
    WifiConfig cfg;
    cfg.apSsid = "Dash";
    cfg.apPassword = "secret-ap-pass";
    cfg.apMode = ApMode::Timeout;
    cfg.apMinutes = 15;
    cfg.staEnabled = true;
    cfg.networks = {{"Phone hotspot", "hotspot-pass"}, {"Home", "home-pass-1"}, {"Garage", "garage-pass"}};
    const std::string text = serializeWifiConfig(cfg);
    WifiConfig back;
    std::string err;
    TEST_ASSERT_TRUE_MESSAGE(parseWifiConfig(text.data(), text.size(), back, err), err.c_str());
    TEST_ASSERT_EQUAL_STRING("Dash", back.apSsid.c_str());
    TEST_ASSERT_EQUAL_STRING("secret-ap-pass", back.apPassword.c_str());
    TEST_ASSERT_EQUAL(int(ApMode::Timeout), int(back.apMode));
    TEST_ASSERT_EQUAL(15, back.apMinutes);
    TEST_ASSERT_TRUE(back.staEnabled);
    TEST_ASSERT_TRUE(back.networks == cfg.networks);
}

// Firmware with room for one network must still read the file: it starts with new settings when
// it does not.
void test_the_first_network_is_where_older_firmware_has_it() {
    const char* const old = R"({"schema":1,"sta":{"enabled":true,"ssid":"Home","password":"home-pass-1"}})";
    WifiConfig cfg;
    std::string err;
    TEST_ASSERT_TRUE(parseWifiConfig(old, strlen(old), cfg, err));
    TEST_ASSERT_TRUE(cfg.staEnabled);
    TEST_ASSERT_EQUAL(1, int(cfg.networks.size()));
    TEST_ASSERT_TRUE(cfg.networks[0] == (WifiNetwork{"Home", "home-pass-1"}));
    cfg.networks.push_back({"Phone", "hotspot-pass"});
    std::string text;
    for (char c : serializeWifiConfig(cfg)) {
        if (c != ' ' && c != '\r' && c != '\n') text.push_back(c);
    }
    TEST_ASSERT_TRUE(text.find(R"("sta":{"enabled":true,"ssid":"Home","password":"home-pass-1",)") != std::string::npos);

    // On without a network is off, and what does not fit is left out.
    const char* const none = R"({"sta":{"enabled":true,"ssid":"","password":""}})";
    TEST_ASSERT_TRUE(parseWifiConfig(none, strlen(none), cfg, err));
    TEST_ASSERT_FALSE(cfg.staEnabled);
    TEST_ASSERT_EQUAL(0, int(cfg.networks.size()));
    const char* const five = R"({"sta":{"enabled":true,"ssid":"A","others":[{"ssid":"B"},5,{"ssid":"C"},{"ssid":"D"},{"ssid":"E"}]}})";
    TEST_ASSERT_TRUE(parseWifiConfig(five, strlen(five), cfg, err));
    TEST_ASSERT_EQUAL(int(kMaxNetworks), int(cfg.networks.size()));
    TEST_ASSERT_EQUAL_STRING("C", cfg.networks[2].ssid.c_str());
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
    TEST_ASSERT_TRUE_MESSAGE(apply(cfg, R"({"sta":{"enabled":true,"networks":[{"ssid":"Home","password":"home-pass-1"}]}})", err), err.c_str());
    TEST_ASSERT_EQUAL_STRING("home-pass-1", cfg.network("Home")->password.c_str());

    // On the list already, no password field: the password stays. A new one without: open.
    TEST_ASSERT_TRUE(apply(cfg, R"({"sta":{"enabled":false}})", err));
    TEST_ASSERT_FALSE(cfg.staEnabled);
    TEST_ASSERT_TRUE(apply(cfg, R"({"sta":{"networks":[{"ssid":"Open cafe"},{"ssid":"Home"}]}})", err));
    TEST_ASSERT_EQUAL_STRING("home-pass-1", cfg.network("Home")->password.c_str());
    TEST_ASSERT_EQUAL_STRING("", cfg.network("Open cafe")->password.c_str());
    TEST_ASSERT_TRUE(cfg.hasOpenNetwork());
    TEST_ASSERT_TRUE(cfg.network("open cafe") == nullptr);

    // Off the list, and its password is gone.
    TEST_ASSERT_TRUE(apply(cfg, R"({"sta":{"networks":[]}})", err));
    TEST_ASSERT_TRUE(apply(cfg, R"({"sta":{"networks":[{"ssid":"Home"}]}})", err));
    TEST_ASSERT_EQUAL_STRING("", cfg.network("Home")->password.c_str());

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
    TEST_ASSERT_FALSE(apply(cfg, R"({"sta":{"networks":[{"ssid":"Home","password":"short"}]}})", err));
    TEST_ASSERT_FALSE(apply(cfg, R"({"sta":{"networks":[5]}})", err));
    TEST_ASSERT_EQUAL(0, int(cfg.networks.size()));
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
    TEST_ASSERT_EQUAL_STRING("Add a network first.", problem([](WifiConfig& c) { c.staEnabled = true; }).c_str());
    const std::string ssid = "Enter the name of the network to join (up to 32 characters).";
    TEST_ASSERT_EQUAL_STRING(ssid.c_str(), problem([](WifiConfig& c) { c.networks = {{"", ""}}; }).c_str());
    TEST_ASSERT_EQUAL_STRING(ssid.c_str(),
                             problem([](WifiConfig& c) { c.networks = {{std::string(33, 'a'), ""}}; }).c_str());
    TEST_ASSERT_EQUAL_STRING("Three networks at most: remove one first.",
                             problem([](WifiConfig& c) { c.networks = {{"a", ""}, {"b", ""}, {"c", ""}, {"d", ""}}; }).c_str());
    TEST_ASSERT_EQUAL_STRING("That network is on the list twice.",
                             problem([](WifiConfig& c) { c.networks = {{"a", ""}, {"b", ""}, {"a", "12345678"}}; }).c_str());
    TEST_ASSERT_EQUAL_STRING("The network password can have at most 64 characters.",
                             problem([](WifiConfig& c) { c.networks = {{"a", std::string(65, 'a')}}; }).c_str());
    TEST_ASSERT_EQUAL_STRING("A Wi-Fi password has at least 8 characters (leave it empty for an open network).",
                             problem([](WifiConfig& c) { c.networks = {{"a", "1234567"}}; }).c_str());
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
    WifiConfig defaults;
    defaults.apMode = ApMode::Always;  // that of a file that does not say it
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
    const std::string devices = cfg.page.devices;
    // Off and on again: the same password, and who logged in stays logged in.
    TEST_ASSERT_TRUE(apply(cfg, R"({"page":{"open":false}})", err));
    TEST_ASSERT_TRUE(apply(cfg, R"({"page":{"open":true,"password":""}})", err));
    TEST_ASSERT_EQUAL_STRING(devices.c_str(), cfg.page.devices.c_str());
    // A new password: everybody has to log in again.
    TEST_ASSERT_TRUE(apply(cfg, R"({"page":{"password":"another one"}})", err));
    TEST_ASSERT_TRUE(cfg.page.open);
    TEST_ASSERT_TRUE(devices != cfg.page.devices);
}

void test_page_stays_closed_on_a_network_without_password() {
    const std::string refused = "The page cannot be open on a network without a Wi-Fi password: anybody can join it.";
    WifiConfig cfg;
    std::string err;
    TEST_ASSERT_TRUE(apply(cfg, R"({"sta":{"enabled":true,"networks":[{"ssid":"Open cafe"}]}})", err));
    TEST_ASSERT_FALSE(apply(cfg, R"({"page":{"open":true,"password":"garage door"}})", err));
    TEST_ASSERT_EQUAL_STRING(refused.c_str(), err.c_str());
    TEST_ASSERT_TRUE(apply(cfg, R"({"sta":{"networks":[{"ssid":"Home","password":"home-pass-1"}]},"page":{"open":true,"password":"garage door"}})", err));
    TEST_ASSERT_FALSE(apply(cfg, R"({"sta":{"networks":[{"ssid":"Home"},{"ssid":"Open cafe"}]}})", err));
    TEST_ASSERT_EQUAL_STRING(refused.c_str(), err.c_str());
    TEST_ASSERT_EQUAL(1, int(cfg.networks.size()));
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
        R"({"ap":{"password":"my own password"},"page":{"open":true,"salt":"aa","key":"bb","rounds":5}})",
        R"({"ap":{"password":"my own password"},"page":{"open":true,"salt":"aa","devices":"bb","rounds":5}})",
        R"({"ap":{"password":"my own password"},"sta":{"enabled":true,"ssid":"Open cafe"},"page":{"open":true,"salt":"aa","hash":"bb","key":"cc","rounds":5}})",
        R"({"ap":{"password":"my own password"},"sta":{"enabled":true,"ssid":"Home","password":"home-pass-1","others":[{"ssid":"Open cafe"}]},"page":{"open":true,"salt":"aa","hash":"bb","key":"cc","rounds":5}})",
    };
    for (const char* json : closed) {
        TEST_ASSERT_TRUE_MESSAGE(parseWifiConfig(json, strlen(json), back, err), json);
        TEST_ASSERT_FALSE_MESSAGE(back.page.open, json);
        TEST_ASSERT_EQUAL_STRING("my own password", back.apPassword.c_str());
    }
}

// Up to 0.9.1 the file has a "key", which every request carried readable over the network.
void test_the_key_of_older_firmware_is_not_used() {
    WifiConfig cfg;
    std::string err;
    const char* old = R"({"ap":{"password":"my own password"},"page":{"open":true,"salt":"aa","hash":"bb","key":"cc","rounds":5}})";
    TEST_ASSERT_TRUE(parseWifiConfig(old, strlen(old), cfg, err));
    // The password still works; the dashboard makes `devices` at its start.
    TEST_ASSERT_TRUE(cfg.page.open);
    TEST_ASSERT_TRUE(cfg.page.hasPassword());
    TEST_ASSERT_EQUAL_STRING("", cfg.page.devices.c_str());
    cfg.page.devices = "dd";
    // Gone from the file. Such firmware wants both a hash and a key before it opens the page, so
    // going back to it opens nothing.
    const std::string text = serializeWifiConfig(cfg);
    TEST_ASSERT_TRUE(text.find("\"key\"") == std::string::npos);
    TEST_ASSERT_TRUE(text.find("cc") == std::string::npos);
    TEST_ASSERT_TRUE(text.find("\"devices\": \"dd\"") != std::string::npos);
}

// Random numbers for a test: a plain xorshift.
uint32_t randomState = 1;
uint32_t testRandom() {
    randomState ^= randomState << 13;
    randomState ^= randomState >> 17;
    randomState ^= randomState << 5;
    return randomState;
}

void test_a_password_of_its_own() {
    std::set<char> seen;
    std::set<std::string> passwords;
    for (int i = 0; i < 500; ++i) {
        WifiConfig cfg;
        cfg.apSsid = "Dash";
        TEST_ASSERT_TRUE(cfg.hasDefaultPassword());
        cfg.newApPassword(testRandom);
        TEST_ASSERT_FALSE(cfg.hasDefaultPassword());
        TEST_ASSERT_TRUE(cfg.apPasswordNew);
        TEST_ASSERT_EQUAL(int(kNewApPasswordLength), int(cfg.apPassword.size()));
        TEST_ASSERT_EQUAL_STRING("", checkWifiConfig(cfg).c_str());
        TEST_ASSERT_EQUAL_STRING("Dash", cfg.apSsid.c_str());  // nothing else changes
        seen.insert(cfg.apPassword.begin(), cfg.apPassword.end());
        passwords.insert(cfg.apPassword);
    }
    TEST_ASSERT_EQUAL(500, int(passwords.size()));
    TEST_ASSERT_EQUAL(31, int(seen.size()));  // every letter and digit that is allowed, and no other
    for (const char lookAlike : {'0', 'o', 'O', '1', 'l', 'I', 'i'}) TEST_ASSERT_EQUAL(0, int(seen.count(lookAlike)));
}

// The screen shows the password until a phone has used it, also after a restart.
void test_a_new_password_is_remembered_as_new() {
    WifiConfig cfg, back;
    std::string err;
    cfg.newApPassword(testRandom);
    const auto again = [&] {
        const std::string text = serializeWifiConfig(cfg);
        TEST_ASSERT_TRUE_MESSAGE(parseWifiConfig(text.data(), text.size(), back, err), err.c_str());
        TEST_ASSERT_EQUAL_STRING(cfg.apPassword.c_str(), back.apPassword.c_str());
    };
    again();
    TEST_ASSERT_TRUE(back.apPasswordNew);
    TEST_ASSERT_TRUE(apply(cfg, R"({"ap":{"mode":"timeout"}})", err));
    TEST_ASSERT_TRUE(cfg.apPasswordNew);
    TEST_ASSERT_TRUE(apply(cfg, R"({"ap":{"password":"my own password"}})", err));
    TEST_ASSERT_FALSE(cfg.apPasswordNew);  // whoever chose it knows it
    again();
    TEST_ASSERT_FALSE(back.apPasswordNew);
}

void test_the_old_default_password_cannot_be_chosen() {
    WifiConfig cfg;
    cfg.apPassword = "my own password";
    std::string err;
    TEST_ASSERT_FALSE(apply(cfg, R"({"ap":{"password":"mx5dashboard"}})", err));
    TEST_ASSERT_EQUAL_STRING("Every dashboard once had that password: choose another one.", err.c_str());
    TEST_ASSERT_EQUAL_STRING("my own password", cfg.apPassword.c_str());
    // A file that has it is read, with everything else in it.
    const char* const old = R"({"ap":{"password":"mx5dashboard"},"sta":{"enabled":true,"ssid":"Home"}})";
    TEST_ASSERT_TRUE(parseWifiConfig(old, strlen(old), cfg, err));
    TEST_ASSERT_TRUE(cfg.hasDefaultPassword() && cfg.staEnabled);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_password_of_its_own);
    RUN_TEST(test_a_new_password_is_remembered_as_new);
    RUN_TEST(test_the_old_default_password_cannot_be_chosen);
    RUN_TEST(test_defaults_are_valid);
    RUN_TEST(test_an_existing_file_keeps_its_mode);
    RUN_TEST(test_round_trip);
    RUN_TEST(test_the_first_network_is_where_older_firmware_has_it);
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
    RUN_TEST(test_the_key_of_older_firmware_is_not_used);
    return UNITY_END();
}
