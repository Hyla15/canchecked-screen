#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "dashcore/wifi_config.h"

// Wi-Fi: the dashboard's own access point with a captive portal (DNS answers every name
// with 192.168.4.1), mDNS (<hostname>.local), and optionally one of up to three home networks
// and phone hotspots: the strongest in range, and the same one until it is gone. Settings in
// /config/wifi.json (dash::WifiConfig); when it tries which network: dashcore/wifi_join.h.
//
// The radio is only touched from the net task (begin/loop). Other tasks read a status
// copy and hand over changes, which the net task applies in its next loop.
namespace net {

constexpr uint8_t kApIp[4] = {192, 168, 4, 1};

enum class StaState : uint8_t {
    Off,         // no network to join
    Searching,   // looking which of the networks is the strongest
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
    std::string staSsid;  // the network it is on, or tried last
    std::string staIp;
    int8_t staRssi = 0;
    uint8_t channel = 0;
    std::string staProblem;  // why the last try failed, for the user; "" if none
    uint32_t staRetryInS = 0;
    bool staWaitsForPhones = false;  // no tries while a phone is on the access point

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

// Joins this network of the list now, also when another one is stronger or in use. False when it
// is not on the list or joining is switched off. When it does not work, the dashboard goes on
// with the others.
bool join(const std::string& ssid, std::string& err);

// What the screen says about the network (dash::JoinNotice). `number` changes with it, so the
// text is only needed then.
struct Notice {
    bool visible = false;
    bool problem = false;
    std::string top;
    std::string bottom;
};
uint32_t noticeNumber();
Notice notice();

// Back to the default access point; the home network is switched off.
bool resetToDefaults(std::string& err);

void requestScan();
// Networks found by the last scan, strongest first. `running` while scanning.
std::vector<ScanEntry> scanResults(bool& running, uint32_t& ageMs);

}  // namespace net
