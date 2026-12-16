#include "wifi_manager.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>

#include <algorithm>
#include <atomic>

#include "app/app_state.h"
#include "app/lock.h"
#include "dashcore/ms_time.h"
#include "dashcore/request_guard.h"
#include "page_password.h"
#include "storage/fs_util.h"

namespace net {
namespace {

constexpr const char* kPath = "/config/wifi.json";
constexpr uint32_t kConnectTimeoutMs = 20000;
constexpr uint32_t kReconnectAfterLossMs = 5000;
constexpr uint32_t kStatusPeriodMs = 500;
constexpr uint32_t kScanKeepMs = 60000;
constexpr uint8_t kLoginFailuresForPassword = 2;

SemaphoreHandle_t mutex = nullptr;  // guards everything below that other tasks read
dash::WifiConfig settings;          // saved settings
Status cachedStatus;
std::vector<ScanEntry> scanList;
bool scanRunning = false;
uint32_t scanDoneMs = 0;

// Net task only.
dash::WifiConfig applied;  // what the radio uses
bool started = false;
bool apOn = false;
bool dnsOn = false;
bool mdnsOn = false;
DNSServer dns;
uint32_t bootMs = 0;
StaState sta = StaState::Off;
uint32_t staTryStartMs = 0;
uint32_t staNextTryMs = 0;
uint8_t staFailures = 0;
uint8_t staLoginFailures = 0;  // failed logins in a row
std::string staProblem;
uint32_t lastStatusMs = 0;

// Set by the Wi-Fi event callback (Arduino event task).
std::atomic<bool> changed{false};
std::atomic<uint32_t> accessChanges{0};
std::atomic<bool> scanRequested{false};
std::atomic<bool> evGotIp{false};
std::atomic<bool> evDisconnected{false};
std::atomic<int> evReason{0};

// Guards the state above for the tasks that share it.
struct Lock : app::Lock {
    Lock() : app::Lock(mutex) {}
};

IPAddress apIp() { return IPAddress(kApIp[0], kApIp[1], kApIp[2], kApIp[3]); }

// As dashcore/request_guard.h counts: 192.168.4.1 = 0xC0A80401.
uint32_t asNumber(const IPAddress& a) {
    return uint32_t(a[0]) << 24 | uint32_t(a[1]) << 16 | uint32_t(a[2]) << 8 | a[3];
}

// A failed login: a wrong password, but just as well a weak signal or a busy router.
bool loginFailed(int reason) {
    return reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
           reason == WIFI_REASON_HANDSHAKE_TIMEOUT;
}

// `loginFailures`: failed logins in a row, this one included. Only a repeated one points
// at the password.
std::string reasonText(int reason, uint8_t loginFailures) {
    if (loginFailed(reason)) {
        return loginFailures >= kLoginFailuresForPassword
                   ? "The network refused the login " + std::to_string(loginFailures) + " times. Check the password."
                   : "The login to the network did not finish; trying again.";
    }
    switch (reason) {
        case WIFI_REASON_NO_AP_FOUND:
        case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
            return "Network not found. Is it switched on and in range?";
        case 0: return "No answer from the network.";
        default: return "Could not connect (reason " + std::to_string(reason) + ").";
    }
}

uint32_t retryDelayMs(uint8_t failures) {
    switch (failures) {
        case 0:
        case 1: return 10000;
        case 2: return 30000;
        case 3: return 60000;
        default: return 120000;
    }
}

void onEvent(arduino_event_id_t event, arduino_event_info_t info) {
    switch (event) {
        case ARDUINO_EVENT_WIFI_STA_GOT_IP: evGotIp.store(true); break;
        case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
            evReason.store(info.wifi_sta_disconnected.reason);
            evDisconnected.store(true);
            break;
        default: break;
    }
}

bool loadSettings(dash::WifiConfig& out) {
    std::string text;
    if (!storage::readFile(kPath, text)) return true;  // first start: defaults
    std::string err;
    if (!dash::parseWifiConfig(text.data(), text.size(), out, err)) {
        app::logf("[wifi] %s; using the default access point", err.c_str());
        out = dash::WifiConfig{};
        return false;
    }
    return true;
}

bool saveSettings(const dash::WifiConfig& cfg) {
    return storage::writeFileAtomic(kPath, dash::serializeWifiConfig(cfg));
}

void startAp(const dash::WifiConfig& cfg) {
    const IPAddress ip = apIp();
    // DHCP: leases from .2, and this address as DNS server, so phones ask us for every
    // name and the captive portal opens.
    WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0), IPAddress(kApIp[0], kApIp[1], kApIp[2], 2), ip);
    if (!WiFi.softAP(cfg.apSsid.c_str(), cfg.apPassword.c_str(), 1, 0, 4)) {
        app::logf("[wifi] could not start the access point");
        return;
    }
    apOn = true;
    if (!dnsOn) {
        dnsOn = dns.start(53, "*", ip);
    }
    app::logf("[wifi] access point '%s' on %s", cfg.apSsid.c_str(), ip.toString().c_str());
}

void stopAp() {
    if (dnsOn) dns.stop();
    dnsOn = false;
    WiFi.softAPdisconnect(false);
    apOn = false;
    app::logf("[wifi] access point off");
}

void startSta(uint32_t now) {
    evDisconnected.store(false);
    evGotIp.store(false);
    WiFi.begin(applied.staSsid.c_str(), applied.staPassword.empty() ? nullptr : applied.staPassword.c_str());
    sta = StaState::Connecting;
    staTryStartMs = now;
    app::logf("[wifi] joining '%s'", applied.staSsid.c_str());
}

void stopSta() {
    if (sta != StaState::Off) WiFi.disconnect(false, false);
    sta = StaState::Off;
    staFailures = 0;
    staLoginFailures = 0;
    staProblem.clear();
}

void setMode(bool ap, bool staWanted) {
    // STA stays on next to the access point, so a scan works without switching modes.
    wifi_mode_t m = WIFI_MODE_NULL;
    if (ap) m = WIFI_AP_STA;
    else if (staWanted) m = WIFI_STA;
    WiFi.mode(m);
}

// Brings the radio in line with `next`.
void apply(const dash::WifiConfig& next, uint32_t now, bool first) {
    const bool apChanged = first || next.apSsid != applied.apSsid || next.apPassword != applied.apPassword;
    const bool staChanged = first || next.staEnabled != applied.staEnabled ||
                            next.staSsid != applied.staSsid || next.staPassword != applied.staPassword;
    const bool keepAp = first || apOn;  // a timed-out access point stays off until restart
    const bool nameChanged = !first && next.hostname != applied.hostname;
    applied = next;

    if (staChanged) stopSta();
    setMode(keepAp, applied.staEnabled);
    if (keepAp && (apChanged || !apOn)) startAp(applied);
    if (mdnsOn && nameChanged) {  // the page only answers to the new name (dash::isOwnHost)
        MDNS.end();
        mdnsOn = false;
    }
    if (!mdnsOn) {
        mdnsOn = MDNS.begin(applied.hostname.c_str());
        if (mdnsOn) MDNS.addService("http", "tcp", 80);
    }
    if (staChanged && applied.staEnabled) startSta(now);
}

// The network was not joined: say why, and try again later.
void joinFailed(uint32_t now, const std::string& problem) {
    ++staFailures;
    staProblem = problem;
    sta = StaState::Waiting;
    staNextTryMs = now + retryDelayMs(staFailures);
}

void joinFailed(uint32_t now, int reason) {
    staLoginFailures = loginFailed(reason) ? uint8_t(staLoginFailures + 1) : 0;
    joinFailed(now, reasonText(reason, staLoginFailures));
}

void handleSta(uint32_t now) {
    if (!applied.staEnabled) return;

    const bool gotIp = evGotIp.exchange(false);
    if (gotIp && dash::overlapsOwnWifi(asNumber(WiFi.localIP()), asNumber(WiFi.subnetMask()))) {
        // Its devices could not be told from phones on the own Wi-Fi, which need no password.
        WiFi.disconnect(false, false);
        staLoginFailures = 0;
        joinFailed(now, "This network uses the same addresses as the dashboard's own Wi-Fi (192.168.4.x), so the "
                        "dashboard cannot stay on it. Choose other addresses in the router.");
        app::logf("[wifi] '%s': %s", applied.staSsid.c_str(), staProblem.c_str());
    } else if (gotIp) {
        sta = StaState::Connected;
        staFailures = 0;
        staLoginFailures = 0;
        staProblem.clear();
        app::logf("[wifi] joined '%s' as %s", applied.staSsid.c_str(), WiFi.localIP().toString().c_str());
    }
    if (evDisconnected.exchange(false)) {
        const int reason = evReason.load();
        if (sta == StaState::Connected) {
            app::logf("[wifi] lost '%s' (reason %d)", applied.staSsid.c_str(), reason);
            sta = StaState::Waiting;
            staNextTryMs = now + kReconnectAfterLossMs;
            staProblem = "Connection lost; reconnecting.";
        } else if (sta == StaState::Connecting && reason != WIFI_REASON_ASSOC_LEAVE) {
            joinFailed(now, reason);
            app::logf("[wifi] '%s': %s", applied.staSsid.c_str(), staProblem.c_str());
        }
    }
    if (sta == StaState::Connecting && dash::msElapsed(now, staTryStartMs, kConnectTimeoutMs)) {
        WiFi.disconnect(false, false);
        joinFailed(now, 0);
    }
    if (sta == StaState::Waiting && dash::msReached(now, staNextTryMs)) startSta(now);
}

void handleApTimeout(uint32_t now) {
    if (!apOn || applied.apMode != dash::ApMode::Timeout) return;
    if (!dash::msElapsed(now, bootMs, uint32_t(applied.apMinutes) * 60000u)) return;
    if (WiFi.softAPgetStationNum() > 0) return;  // someone is using it: keep it
    stopAp();
    setMode(false, applied.staEnabled);
}

bool scanning() {
    Lock l;
    return scanRunning;
}

void handleScan(uint32_t now) {
    if (scanRequested.exchange(false)) {
        if (!scanning() && (apOn || applied.staEnabled)) {
            if (WiFi.scanNetworks(true, false) == WIFI_SCAN_FAILED) {
                app::logf("[wifi] scan failed to start");
            } else {
                Lock l;
                scanRunning = true;
            }
        }
    }
    if (!scanning()) return;
    const int16_t n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) return;
    std::vector<ScanEntry> found;
    for (int16_t i = 0; i < n; ++i) {
        ScanEntry e;
        e.ssid = WiFi.SSID(i).c_str();
        if (e.ssid.empty()) continue;
        e.rssi = int8_t(WiFi.RSSI(i));
        e.open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
        auto same = std::find_if(found.begin(), found.end(), [&](const ScanEntry& f) { return f.ssid == e.ssid; });
        if (same == found.end()) found.push_back(e);
        else if (e.rssi > same->rssi) *same = e;
    }
    WiFi.scanDelete();
    std::sort(found.begin(), found.end(), [](const ScanEntry& a, const ScanEntry& b) { return a.rssi > b.rssi; });
    Lock l;
    scanList = std::move(found);
    scanRunning = false;
    scanDoneMs = now;
}

void updateStatus(uint32_t now) {
    Status s;
    s.apOn = apOn;
    s.apSsid = applied.apSsid;
    s.apIp = apIp().toString().c_str();
    s.apClients = apOn ? WiFi.softAPgetStationNum() : 0;
    if (apOn && applied.apMode == dash::ApMode::Timeout) {
        const uint32_t end = uint32_t(applied.apMinutes) * 60000u;
        const uint32_t up = dash::msAge(now, bootMs);
        s.apOffInS = up < end ? (end - up + 999) / 1000 : 1;
    }
    s.apDefaultPassword = applied.apPassword == dash::kDefaultApPassword;
    s.staEnabled = applied.staEnabled;
    s.sta = sta;
    s.staSsid = applied.staSsid;
    if (sta == StaState::Connected) {
        s.staIp = WiFi.localIP().toString().c_str();
        s.staRssi = int8_t(WiFi.RSSI());
    }
    s.channel = uint8_t(WiFi.channel());
    s.staProblem = staProblem;
    if (sta == StaState::Waiting) {
        const int32_t left = dash::msUntil(now, staNextTryMs);
        s.staRetryInS = left > 0 ? uint32_t(left + 999) / 1000 : 0;
    }
    s.hostname = applied.hostname;
    Lock l;
    cachedStatus = s;
}

// Saves `next` and makes it the settings in use (the net task applies them).
bool useSettings(const dash::WifiConfig& next, std::string& err) {
    if (mutex == nullptr) {
        err = "Wi-Fi is not running.";
        return false;
    }
    if (!saveSettings(next)) {
        err = "The settings could not be saved.";
        return false;
    }
    bool access;
    {
        Lock l;
        access = settings.page != next.page;
        settings = next;
    }
    if (access) accessChanges.fetch_add(1);
    changed.store(true);
    return true;
}

}  // namespace

const char* staStateName(StaState s) {
    switch (s) {
        case StaState::Off: return "off";
        case StaState::Connecting: return "connecting";
        case StaState::Connected: return "connected";
        case StaState::Waiting: return "waiting";
    }
    return "?";
}

void begin() {
    if (mutex == nullptr) mutex = xSemaphoreCreateMutex();
    dash::WifiConfig cfg;
    loadSettings(cfg);
    {
        Lock l;
        settings = cfg;
    }
    bootMs = millis();
    WiFi.persistent(false);  // settings live in wifi.json, not in the Wi-Fi NVS
    WiFi.setAutoReconnect(false);
    // No modem sleep: the dashboard runs on the car's power, and asleep the radio only hears
    // the router at each beacon, which adds delay to every answer and on a weak signal makes
    // downloads and the web page stall. Applied when the station starts.
    WiFi.setSleep(false);
    WiFi.setHostname(cfg.hostname.c_str());
    WiFi.onEvent(onEvent);
    apply(cfg, bootMs, true);
    started = true;
    updateStatus(bootMs);
}

void loop(uint32_t now) {
    if (!started) return;
    if (changed.exchange(false)) {
        dash::WifiConfig next;
        {
            Lock l;
            next = settings;
        }
        apply(next, now, false);
    }
    handleSta(now);
    handleApTimeout(now);
    handleScan(now);
    if (dash::msElapsed(now, lastStatusMs, kStatusPeriodMs)) {
        lastStatusMs = now;
        updateStatus(now);
    }
}

Status status() {
    if (mutex == nullptr) return Status{};
    Lock l;
    return cachedStatus;
}

dash::WifiConfig config() {
    if (mutex == nullptr) return dash::WifiConfig{};
    Lock l;
    return settings;
}

uint32_t accessGeneration() { return accessChanges.load(); }

bool change(const char* json, size_t len, std::string& err) {
    dash::WifiConfig next = config();
    return dash::applyWifiChange(next, json, len, setPagePassword, err) && useSettings(next, err);
}

bool resetToDefaults(std::string& err) { return useSettings(dash::WifiConfig{}, err); }

void requestScan() { scanRequested.store(true); }

std::vector<ScanEntry> scanResults(bool& running, uint32_t& ageMs) {
    if (mutex == nullptr) {
        running = false;
        ageMs = 0;
        return {};
    }
    Lock l;
    running = scanRunning;
    const uint32_t age = dash::msAge(millis(), scanDoneMs);
    ageMs = scanDoneMs == 0 ? 0 : age;
    if (scanDoneMs != 0 && age > kScanKeepMs) return {};
    return scanList;
}

}  // namespace net
