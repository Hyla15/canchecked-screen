#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Wi-Fi settings: /config/wifi.json (see docs/profile-schema.md).
//
// The dashboard always has its own access point, so the web page can be reached without
// any other network. Joining a home network or phone hotspot is optional (for using the
// web page from the garage, and later for updates from GitHub).

namespace dash {

constexpr int kWifiSchema = 1;
constexpr const char* kDefaultApSsid = "MX5-Dash";
constexpr const char* kDefaultApPassword = "mx5dashboard";
constexpr const char* kDefaultHostname = "mx5dash";

enum class ApMode : uint8_t {
    Always,   // access point always on
    Timeout,  // off after apMinutes, unless a phone is connected to it
};

struct WifiConfig {
    std::string apSsid = kDefaultApSsid;
    std::string apPassword = kDefaultApPassword;
    ApMode apMode = ApMode::Always;
    uint16_t apMinutes = 10;

    bool staEnabled = false;
    std::string staSsid;
    std::string staPassword;  // empty: open network

    std::string hostname = kDefaultHostname;  // mDNS: <hostname>.local
};

const char* apModeName(ApMode m);

bool parseWifiConfig(const char* json, size_t len, WifiConfig& out, std::string& err);
std::string serializeWifiConfig(const WifiConfig& cfg);

// Applies a change from the web interface:
//   {"ap":{"ssid","password","mode","minutes"},"sta":{"enabled","ssid","password"}}
// Every field is optional. A password that is left out stays as it is, except that a new
// network name without a password clears the old network's password. The result is
// checked; on an error `cfg` is unchanged and `err` says what is wrong.
bool applyWifiChange(WifiConfig& cfg, const char* json, size_t len, std::string& err);

// Empty if the settings are usable, otherwise the problem in words for the user.
std::string checkWifiConfig(const WifiConfig& cfg);

}  // namespace dash
