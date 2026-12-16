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
#include "dashcore/wifi_join.h"
#include "page_password.h"
#include "storage/fs_util.h"

namespace net {
namespace {

constexpr const char* kPath = "/config/wifi.json";
constexpr uint32_t kConnectTimeoutMs = 20000;
constexpr uint32_t kReconnectAfterLossMs = 5000;
constexpr uint32_t kNextNetworkMs = 1000;  // after the network somebody asked for did not work
constexpr uint32_t kApplyDelayMs = 400;    // so the answer to a change is sent before the radio drops it
constexpr uint32_t kStatusPeriodMs = 500;
constexpr uint32_t kScanKeepMs = 60000;
constexpr uint8_t kLoginFailuresForPassword = 2;

SemaphoreHandle_t mutex = nullptr;  // guards everything below that other tasks read
dash::WifiConfig settings;          // saved settings
Status cachedStatus;
std::vector<ScanEntry> scanList;
bool scanRunning = false;
uint32_t scanDoneMs = 0;
std::string joinRequest;  // join(), until the net task has it
Notice noticeShown;

// Net task only.
dash::WifiConfig applied;  // what the radio uses
bool started = false;
bool apOn = false;
bool dnsOn = false;
bool mdnsOn = false;
DNSServer dns;
uint32_t bootMs = 0;
StaState sta = StaState::Off;
dash::WifiNetwork current;  // being joined, or joined
std::string wanted;         // the network somebody asked for, until it was tried
std::string failedSsid;     // what did not work the last time: first another one
size_t unseenTurn = 0;      // which one to try when none is seen
bool staAsked = false;      // somebody waits for the next try, so a phone on the access point does not stop it
dash::JoinNotice joinNotice;
uint32_t staTryStartMs = 0;
uint32_t staNextTryMs = 0;
uint8_t staLoginFailures = 0;  // failed logins in a row
std::string staProblem;
uint32_t lastStatusMs = 0;

// Set by the Wi-Fi event callback (Arduino event task).
std::atomic<bool> changed{false};
std::atomic<uint32_t> changedAtMs{0};
std::atomic<uint32_t> noticeChanges{0};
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

dash::JoinProblem problemOf(int reason, uint8_t loginFailures) {
    if (loginFailed(reason)) {
        return loginFailures >= kLoginFailuresForPassword ? dash::JoinProblem::Password : dash::JoinProblem::Login;
    }
    switch (reason) {
        case WIFI_REASON_NO_AP_FOUND:
        case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY: return dash::JoinProblem::NotFound;
        case 0: return dash::JoinProblem::NoAnswer;
        default: return dash::JoinProblem::Other;
    }
}

unsigned phonesOnAp() { return apOn ? unsigned(WiFi.softAPgetStationNum()) : 0; }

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

void joinNetwork(const dash::WifiNetwork& n, uint32_t now) {
    if (n.ssid != current.ssid) staLoginFailures = 0;
    current = n;
    evDisconnected.store(false);
    evGotIp.store(false);
    WiFi.begin(n.ssid.c_str(), n.password.empty() ? nullptr : n.password.c_str());
    sta = StaState::Connecting;
    staTryStartMs = now;
    app::logf("[wifi] joining '%s'", n.ssid.c_str());
}

bool scanning() {
    Lock l;
    return scanRunning;
}

// False when the radio cannot scan now. One that is running already will do.
bool startScan() {
    if (scanning()) return true;
    if (WiFi.scanNetworks(true, false) == WIFI_SCAN_FAILED) {
        app::logf("[wifi] scan failed to start");
        return false;
    }
    Lock l;
    scanRunning = true;
    return true;
}

void trySoon(uint32_t now) {
    sta = StaState::Waiting;
    staNextTryMs = now + kNextNetworkMs;
    staAsked = true;
}

// The next try. With one network, one that was asked for, or one whose first login failed:
// straight at it, which also finds a hidden name. Otherwise a search first; handleScan() goes on
// with what it found.
void startSta(uint32_t now) {
    staAsked = false;
    const dash::WifiNetwork* one = applied.networks.size() == 1 ? &applied.networks[0] : applied.network(wanted);
    if (one == nullptr && staLoginFailures == 1) one = applied.network(current.ssid);
    if (one != nullptr && !scanning()) {
        joinNetwork(*one, now);
    } else if (one == nullptr && startScan()) {
        sta = StaState::Searching;
        staTryStartMs = now;
    } else {
        trySoon(now);  // the radio cannot search and join together
    }
}

void stopSta() {
    if (sta != StaState::Off) WiFi.disconnect(false, false);
    sta = StaState::Off;
    current = dash::WifiNetwork{};
    failedSsid.clear();
    staLoginFailures = 0;
    staProblem.clear();
    joinNotice.restart();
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
    {
        Lock l;
        wanted = joinRequest;
        joinRequest.clear();
    }
    // It stays on a network that is still on the list, unless another one was asked for.
    const dash::WifiNetwork* same = next.network(current.ssid);
    const bool stays = sta == StaState::Connected && next.staEnabled && same != nullptr && *same == current &&
                       (wanted.empty() || wanted == current.ssid);
    // While it is trying, only for another list; while it waits, any change is a reason to try.
    const bool staChanged = first || (!stays && (next.staEnabled != applied.staEnabled || !wanted.empty() ||
                                                 next.networks != applied.networks || sta == StaState::Waiting));
    if (stays) wanted.clear();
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
void joinFailed(uint32_t now, const std::string& problem, dash::JoinProblem why) {
    staProblem = problem;
    sta = StaState::Waiting;
    failedSsid = current.ssid;
    staNextTryMs = now + dash::kJoinAgainMs;
    if (why == dash::JoinProblem::Login) {
        trySoon(now);  // once more: then it is clear whether it is the password
    } else if (!wanted.empty()) {
        wanted.clear();
        if (applied.networks.size() > 1) trySoon(now);  // on with the others
    }
    joinNotice.failed(current.ssid, why, now);
    app::logf("[wifi] '%s': %s", current.ssid.c_str(), problem.c_str());
}

void joinFailed(uint32_t now, int reason) {
    staLoginFailures = loginFailed(reason) ? uint8_t(staLoginFailures + 1) : 0;
    joinFailed(now, reasonText(reason, staLoginFailures), problemOf(reason, staLoginFailures));
}

// The search is done: the strongest network that is on the list. None: one of them all the same,
// each in turn, as a hidden name does not show in a search.
void joinStrongest(const std::vector<ScanEntry>& found, uint32_t now) {
    std::vector<dash::SeenNetwork> seen;
    for (const ScanEntry& e : found) seen.push_back({e.ssid, e.rssi});
    const dash::WifiNetwork* n = dash::chooseNetwork(applied.networks, seen, failedSsid);
    if (n == nullptr) n = &applied.networks[unseenTurn++ % applied.networks.size()];
    joinNetwork(*n, now);
}

void handleSta(uint32_t now) {
    if (!applied.staEnabled) return;

    const bool gotIp = evGotIp.exchange(false) && sta == StaState::Connecting;
    if (gotIp && dash::overlapsOwnWifi(asNumber(WiFi.localIP()), asNumber(WiFi.subnetMask()))) {
        // Its devices could not be told from phones on the own Wi-Fi, which need no password.
        WiFi.disconnect(false, false);
        staLoginFailures = 0;
        joinFailed(now, "This network uses the same addresses as the dashboard's own Wi-Fi (192.168.4.x), so the "
                        "dashboard cannot stay on it. Choose other addresses in the router.",
                   dash::JoinProblem::SameAddresses);
    } else if (gotIp) {
        const std::string ip = WiFi.localIP().toString().c_str();
        sta = StaState::Connected;
        wanted.clear();
        failedSsid.clear();
        staLoginFailures = 0;
        staProblem.clear();
        joinNotice.joined(current.ssid, ip, now);
        app::logf("[wifi] joined '%s' as %s", current.ssid.c_str(), ip.c_str());
    }
    if (evDisconnected.exchange(false)) {
        const int reason = evReason.load();
        if (sta == StaState::Connected) {
            app::logf("[wifi] lost '%s' (reason %d)", current.ssid.c_str(), reason);
            sta = StaState::Waiting;
            staNextTryMs = now + kReconnectAfterLossMs;
            staAsked = true;
            staProblem = "Connection lost; reconnecting.";
            joinNotice.lost();
        } else if (sta == StaState::Connecting && reason != WIFI_REASON_ASSOC_LEAVE) {
            joinFailed(now, reason);
        }
    }
    if (sta == StaState::Connecting && dash::msElapsed(now, staTryStartMs, kConnectTimeoutMs)) {
        WiFi.disconnect(false, false);
        joinFailed(now, 0);
    }
    if (sta == StaState::Searching && dash::msElapsed(now, staTryStartMs, kConnectTimeoutMs)) {
        sta = StaState::Waiting;  // the radio never finished: another search later
        staNextTryMs = now + dash::kJoinAgainMs;
    }
    if (sta == StaState::Waiting && dash::mayJoinNow(now, staNextTryMs, phonesOnAp(), staAsked)) startSta(now);
}

void handleApTimeout(uint32_t now) {
    if (!apOn || applied.apMode != dash::ApMode::Timeout) return;
    if (!dash::msElapsed(now, bootMs, uint32_t(applied.apMinutes) * 60000u)) return;
    if (phonesOnAp() > 0) return;  // someone is using it: keep it
    stopAp();
    setMode(false, applied.staEnabled);
}

void handleScan(uint32_t now) {
    // Not while joining: the radio refuses it. The request waits until that is done.
    if (sta != StaState::Connecting && scanRequested.exchange(false) && (apOn || applied.staEnabled)) startScan();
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
    if (sta == StaState::Searching) joinStrongest(found, now);
    Lock l;
    scanList = std::move(found);
    scanRunning = false;
    scanDoneMs = now;
}

// Hands the display task what it has to say, when that is something else than before.
void updateNotice(uint32_t now) {
    Notice n;
    if (joinNotice.visible(now)) n = Notice{true, joinNotice.problem(), joinNotice.top(), joinNotice.bottom()};
    if (n.visible == noticeShown.visible && n.problem == noticeShown.problem && n.top == noticeShown.top &&
        n.bottom == noticeShown.bottom) {
        return;
    }
    {
        Lock l;
        noticeShown = n;
    }
    noticeChanges.fetch_add(1);
}

void updateStatus(uint32_t now) {
    Status s;
    s.apOn = apOn;
    s.apSsid = applied.apSsid;
    s.apIp = apIp().toString().c_str();
    s.apClients = uint8_t(phonesOnAp());
    if (apOn && applied.apMode == dash::ApMode::Timeout) {
        const uint32_t end = uint32_t(applied.apMinutes) * 60000u;
        const uint32_t up = dash::msAge(now, bootMs);
        s.apOffInS = up < end ? (end - up + 999) / 1000 : 1;
    }
    s.apDefaultPassword = applied.apPassword == dash::kDefaultApPassword;
    s.staEnabled = applied.staEnabled;
    s.sta = sta;
    s.staSsid = current.ssid;
    if (sta == StaState::Connected) {
        s.staIp = WiFi.localIP().toString().c_str();
        s.staRssi = int8_t(WiFi.RSSI());
    }
    s.channel = uint8_t(WiFi.channel());
    s.staProblem = staProblem;
    if (sta == StaState::Waiting) {
        const int32_t left = dash::msUntil(now, staNextTryMs);
        s.staRetryInS = left > 0 ? uint32_t(left + 999) / 1000 : 0;
        s.staWaitsForPhones = s.apClients > 0 && !staAsked;
    }
    s.hostname = applied.hostname;
    Lock l;
    cachedStatus = s;
}

// The net task applies the settings in a moment, once the answer to the request is sent.
void applySoon() {
    changedAtMs.store(millis());
    changed.store(true);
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
    applySoon();
    return true;
}

}  // namespace

const char* staStateName(StaState s) {
    switch (s) {
        case StaState::Off: return "off";
        case StaState::Searching: return "searching";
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
    if (changed.load() && dash::msElapsed(now, changedAtMs.load(), kApplyDelayMs)) {
        changed.store(false);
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
    updateNotice(now);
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

bool join(const std::string& ssid, std::string& err) {
    const dash::WifiConfig now = config();
    if (!now.staEnabled || now.network(ssid) == nullptr) {
        err = "That network is not on the list.";
        return false;
    }
    {
        Lock l;
        joinRequest = ssid;
    }
    applySoon();
    return true;
}

uint32_t noticeNumber() { return noticeChanges.load(); }

Notice notice() {
    if (mutex == nullptr) return Notice{};
    Lock l;
    return noticeShown;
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
    running = scanRunning || scanRequested.load();
    const uint32_t age = dash::msAge(millis(), scanDoneMs);
    ageMs = scanDoneMs == 0 ? 0 : age;
    if (scanDoneMs != 0 && age > kScanKeepMs) return {};
    return scanList;
}

}  // namespace net
