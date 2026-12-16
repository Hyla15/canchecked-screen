#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "dashcore/wifi_config.h"

// Wi-Fi: the dashboard's own access point with a captive portal (DNS answers every name
// with 192.168.4.1), mDNS (<hostname>.local), and optionally a home network or phone
// hotspot. Settings in /config/wifi.json (dash::WifiConfig).
//
// The radio is only touched from the net task (begin/loop). Other tasks read a status
// copy and hand over changes, which the net task applies in its next loop.
namespace net {

constexpr uint8_t kApIp[4] = {192, 168, 4, 1};

enum class StaState : uint8_t {
    Off,         // no network to join
    Connecting,  // trying now
    Connected,
    Waiting,     // the last try failed (or the connection was lost); retrying later
};

const char* staStateName(StaState s);

struct Status {
    bool apOn = false;
    std::string apSsid;
    std::string apIp;
    uint8_t apClients = 0;
    uint32_t apOffInS = 0;  // timeout mode: seconds until the access point goes off (0 = never)
    bool apDefaultPassword = false;

    bool staEnabled = false;
    StaState sta = StaState::Off;
    std::string staSsid;
    std::string staIp;
    int8_t staRssi = 0;
    uint8_t channel = 0;
    std::string staProblem;  // why the last try failed, for the user; "" if none
    uint32_t staRetryInS = 0;

    std::string hostname;
};

struct ScanEntry {
    std::string ssid;
    int8_t rssi = 0;
    bool open = false;
};

// Net task only.
void begin();
void loop(uint32_t nowMs);

// Any task.
Status status();
dash::WifiConfig config();

// Counts the changes of who may use the page on other networks (dash::PageAccess): what was
// given out before the last one counts no more.
uint32_t accessGeneration();

// Checks and saves a change from the web interface (see dash::applyWifiChange). The net
// task applies it within a moment.
bool change(const char* json, size_t len, std::string& err);

// Back to the default access point; the home network is switched off.
bool resetToDefaults(std::string& err);

void requestScan();
// Networks found by the last scan, strongest first. `running` while scanning.
std::vector<ScanEntry> scanResults(bool& running, uint32_t& ageMs);

}  // namespace net
