#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Wi-Fi settings: /config/wifi.json (see docs/profile-schema.md).
//
// The dashboard always has its own access point, so the web page can be reached without
// any other network. Joining a home network or phone hotspot is optional (for using the
// web page from the garage, and later for updates from GitHub).

namespace dash {

constexpr int kWifiSchema = 1;
constexpr const char* kDefaultApSsid = "MX5-Dash";
// What every dashboard had up to version 0.8.0, and what the settings start with. It is never
// used: the firmware makes a password of its own first (newApPassword).
constexpr const char* kDefaultApPassword = "mx5dashboard";
constexpr size_t kNewApPasswordLength = 10;
constexpr const char* kDefaultHostname = "mx5dash";
constexpr size_t kMaxNetworks = 3;
constexpr size_t kMinPagePassword = 8;
constexpr size_t kMaxPagePassword = 64;

enum class ApMode : uint8_t {
    Always,   // access point always on
    Timeout,  // off after apMinutes, and not within ten minutes of a phone that was on it (ap_timer.h)
};

// The web page on the home network or hotspot: closed, or open after logging in with a password
// of its own (request_guard.h, page_session.h). Only a salted hash of that password is kept.
struct PageAccess {
    bool open = false;
    std::string salt;     // hex
    std::string hash;     // hex, "" while no password was ever set
    uint32_t rounds = 0;  // of PBKDF2
    // Hex, no secret: every device that logged in keeps a secret made of the hash and this
    // (deviceSecret). Another one logs them all out; a new password comes with another one. "" in a file
    // of firmware up to 0.9.1: the dashboard then makes one when it starts.
    std::string devices;

    bool hasPassword() const { return !hash.empty(); }
    bool operator==(const PageAccess& o) const {
        return open == o.open && salt == o.salt && hash == o.hash && rounds == o.rounds && devices == o.devices;
    }
    bool operator!=(const PageAccess& o) const { return !(*this == o); }
};

// Makes `salt`, `hash`, `rounds` and a new `devices` for a password (the ESP32's random numbers and
// crypto, so not in this library). False when it could not.
using SetPagePassword = std::function<bool(const std::string& password, PageAccess& out)>;

// A home network or phone hotspot the dashboard may join.
struct WifiNetwork {
    std::string ssid;
    std::string password;  // empty: open network

    bool operator==(const WifiNetwork& o) const { return ssid == o.ssid && password == o.password; }
    bool operator!=(const WifiNetwork& o) const { return !(*this == o); }
};

struct WifiConfig {
    std::string apSsid = kDefaultApSsid;
    std::string apPassword = kDefaultApPassword;
    bool apPasswordNew = false;  // the dashboard made it and no phone has used it: the screen shows it
    ApMode apMode = ApMode::Timeout;  // a file without a mode is from before this default: Always
    uint16_t apMinutes = 10;

    bool staEnabled = false;
    std::vector<WifiNetwork> networks;  // the dashboard joins the strongest (wifi_join.h)

    bool hasDefaultPassword() const { return apPassword == kDefaultApPassword; }
    // Another password for the dashboard's own Wi-Fi, to show on the screen: letters and digits
    // that cannot be taken for one another. `random` gives 32 random bits.
    void newApPassword(uint32_t (*random)());

    // The network with this name on the list; nullptr when it is not.
    const WifiNetwork* network(const std::string& ssid) const;
    // Whether one of them has no password, so anybody can join it.
    bool hasOpenNetwork() const;

    PageAccess page;  // counts for the whole list

    std::string hostname = kDefaultHostname;  // mDNS: <hostname>.local
};

const char* apModeName(ApMode m);

bool parseWifiConfig(const char* json, size_t len, WifiConfig& out, std::string& err);
std::string serializeWifiConfig(const WifiConfig& cfg);

// Applies a change from the web interface:
//   {"ap":{"ssid","password","mode","minutes"},"sta":{"enabled","networks":[{"ssid","password"}]},
//    "page":{"open","password"},"hostname"}
// Every field is optional; "networks" is the whole list. A password that is left out stays as
// it is; for a network that was not on the list it means an open one. The result is checked; on
// an error `cfg` is unchanged and `err` says what is wrong.
bool applyWifiChange(WifiConfig& cfg, const char* json, size_t len, SetPagePassword setPagePassword,
                     std::string& err);

// Empty if the settings are usable, otherwise the problem in words for the user.
std::string checkWifiConfig(const WifiConfig& cfg);

}  // namespace dash
