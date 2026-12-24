#include "wifi_manager.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <lwip/etharp.h>

#include <algorithm>
#include <atomic>
#include <utility>

#include "app/app_state.h"
#include "app/lock.h"
#include "dashcore/ap_timer.h"
#include "dashcore/ms_time.h"
#include "dashcore/request_guard.h"
#include "dashcore/retry.h"
#include "dashcore/router_watch.h"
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

SemaphoreHandle_t changeMutex = nullptr;  // one change of the settings at a time
SemaphoreHandle_t mutex = nullptr;        // guards everything below that other tasks read
dash::WifiConfig settings;          // saved settings
Status cachedStatus;
std::vector<ScanEntry> scanList;
bool scanRunning = false;
uint32_t scanDoneMs = 0;
std::string joinRequest;  // join(), until the net task has it

// Net task only.
dash::WifiConfig applied;  // what the radio uses
bool started = false;
bool apOn = false;
dash::Retry apRetry;  // of an access point that did not start
bool dnsOn = false;
bool mdnsOn = false;
DNSServer dns;
dash::ApTimer apTimer;
StaState sta = StaState::Off;
dash::WifiNetwork current;  // being joined, or joined
dash::RouterWatch routerWatch;
std::string wanted;         // the network somebody asked for, until it was tried
std::string failedSsid;     // what did not work the last time: first another one
size_t unseenTurn = 0;      // which one to try when none is seen
bool staAsked = false;      // somebody waits for the next try, so a phone on the access point does not stop it
uint32_t staTryStartMs = 0;
uint32_t staNextTryMs = 0;
uint8_t staLoginFailures = 0;  // failed logins in a row
uint8_t staFailures = 0;       // tries of any kind that did not work, in a row
std::string staProblem;
uint32_t lastStatusMs = 0;

// Set by the Wi-Fi event callback (Arduino event task).
std::atomic<bool> changed{false};
std::atomic<uint32_t> changedAtMs{0};
std::atomic<uint32_t> accessChanges{0};
std::atomic<bool> scanRequested{false};
std::atomic<bool> passwordRequested{false};
std::atomic<uint32_t> shownPassword{0};  // passwordToShow()
std::atomic<bool> evPhoneJoined{false};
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

bool notFound(int reason) {
    return reason == WIFI_REASON_NO_AP_FOUND || reason == WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY;
}

// `loginFailures`: failed logins in a row, this one included. Only a repeated one points
// at the password.
std::string reasonText(int reason, uint8_t loginFailures) {
    if (loginFailed(reason)) {
        return loginFailures >= kLoginFailuresForPassword
                   ? "The network refused the login " + std::to_string(loginFailures) + " times. Check the password."
                   : "The login to the network did not finish; trying again.";
    }
    if (notFound(reason)) return "Network not found. Is it switched on and in range?";
    if (reason == 0) return "No answer from the network.";
    return "Could not connect (reason " + std::to_string(reason) + ").";
}

unsigned phonesOnAp() { return apOn ? unsigned(WiFi.softAPgetStationNum()) : 0; }

void onEvent(arduino_event_id_t event, arduino_event_info_t info) {
    switch (event) {
        case ARDUINO_EVENT_WIFI_STA_GOT_IP: evGotIp.store(true); break;
        case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
            evReason.store(info.wifi_sta_disconnected.reason);
            evDisconnected.store(true);
            break;
        case ARDUINO_EVENT_WIFI_AP_STACONNECTED: evPhoneJoined.store(true); break;
        default: break;
    }
}

// The user's settings are there, but cannot be read or used (they can be of newer firmware): the ones made up for this start do
// not go over them. What the user saves does.
std::atomic<bool> unread{false};

// The saved settings; those of a first start when there are none, or when they cannot be read.
dash::WifiConfig loadSettings() {
    dash::WifiConfig cfg;
    std::string text, err;
    const storage::Found found = storage::readOwnFile(kPath, text);
    unread.store(found == storage::Found::Unread);
    if (found == storage::Found::Unread) app::logf("[wifi] wifi.json cannot be read: new settings until the next start, and the file stays as it is");
    if (found == storage::Found::Yes && !dash::parseWifiConfig(text.data(), text.size(), cfg, err)) {
        unread.store(true);
        app::logf("[wifi] %s; new settings until something is saved, and the file stays as it is", err.c_str());
        return dash::WifiConfig{};
    }
    return cfg;
}

bool saveSettings(const dash::WifiConfig& cfg) {
    if (!storage::writeFileAtomic(kPath, dash::serializeWifiConfig(cfg))) return false;
    unread.store(false);
    return true;
}

// What the dashboard saves without being asked.
bool saveByItself(const dash::WifiConfig& cfg) { return !unread.load() && saveSettings(cfg); }

// The channel of the last network that was joined. The radio has one channel for both: an access point that starts on
// another one has to move at the very moment the dashboard joins, and then the dashboard sometimes hears nothing of the
// router any more (docs/hardening.md, finding 3). Kept in NVS, and only written when it changes.
namespace last_channel {

constexpr const char* kSpace = "net";
constexpr const char* kKey = "channel";

uint8_t load() {
    Preferences p;
    if (!p.begin(kSpace, true)) return 1;  // nothing was joined yet
    return dash::ownWifiChannel(p.getUChar(kKey, 1));
}

void keep(uint8_t channel) {
    Preferences p;
    if (dash::ownWifiChannel(channel) != channel || load() == channel || !p.begin(kSpace, false)) return;
    p.putUChar(kKey, channel);
}

}  // namespace last_channel

void startAp(const dash::WifiConfig& cfg) {
    const IPAddress ip = apIp();
    // DHCP: leases from .2, and this address as DNS server, so phones ask us for every
    // name and the captive portal opens.
    WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0), IPAddress(kApIp[0], kApIp[1], kApIp[2], 2), ip);
    if (!WiFi.softAP(cfg.apSsid.c_str(), cfg.apPassword.c_str(), last_channel::load(), 0, 4)) {
        apRetry.failed(millis());
        if (apRetry.worthALine()) app::logf("[wifi] could not start the access point; trying again");
        return;
    }
    apRetry.started();
    apOn = true;
    evPhoneJoined.store(false);  // that was with the old settings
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
    staFailures = 0;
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
    // One that timed out stays off until the next start, unless somebody needs its new password.
    const bool keepAp = first || apOn || next.apPasswordNew;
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

// The network was not joined: say why, and try again in `againMs`.
void joinFailed(uint32_t now, const std::string& problem, uint32_t againMs) {
    staProblem = problem;
    sta = StaState::Waiting;
    failedSsid = current.ssid;
    staNextTryMs = now + againMs;
    staAsked = againMs < dash::kJoinAgainMs;  // somebody still waits for those
    if (!staAsked && !wanted.empty()) {
        wanted.clear();
        if (applied.networks.size() > 1) trySoon(now);  // on with the others
    }
    app::logf("[wifi] '%s': %s", current.ssid.c_str(), problem.c_str());
}

void joinFailed(uint32_t now, int reason) {
    staLoginFailures = loginFailed(reason) ? uint8_t(std::min(staLoginFailures + 1, 99)) : 0;
    staFailures = uint8_t(std::min(staFailures + 1, 99));
    // After the second failed login in a row it is clear that it is the password.
    const bool quickly = !notFound(reason) && staLoginFailures < kLoginFailuresForPassword;
    joinFailed(now, reasonText(reason, staLoginFailures), dash::joinAgainAfterMs(staFailures, quickly));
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

// Packets that came in from the network that is joined, for dash::RouterWatch. lwIP does not count them in this build.
std::atomic<uint32_t> packetsIn{0};
netif_input_fn passOn = nullptr;

err_t countPacket(pbuf* p, struct netif* from) {
    packetsIn.fetch_add(1, std::memory_order_relaxed);
    return passOn(p, from);
}

// Only lwIP's own task may change its networks and ask something. False: there is no router.
bool withRouter(void (*what)(struct netif*)) {
    struct Job {
        void (*what)(struct netif*);
        bool router;
    } job{what, false};
    esp_netif_tcpip_exec([](void* ctx) -> esp_err_t {
        Job& job = *static_cast<Job*>(ctx);
        auto* const netif = static_cast<struct netif*>(esp_netif_get_netif_impl(WiFi.STA.netif()));
        job.router = netif != nullptr && !ip4_addr_isany(netif_ip4_gw(netif));
        if (job.router) job.what(netif);
        return ESP_OK;
    }, &job);
    return job.router;
}

void watchRouter(uint32_t now) {
    withRouter([](struct netif* netif) {
        if (netif->input == countPacket) return;
        passOn = netif->input;
        netif->input = countPacket;
    });
    routerWatch.joined(now, packetsIn.load());
}

// Whether the network that is joined does not know the dashboard any more.
bool routerGone(uint32_t now) {
    using Do = dash::RouterWatch::Do;
    const Do what = routerWatch.next(now, packetsIn.load());
    if (what == Do::Ask && !withRouter([](struct netif* netif) { etharp_request(netif, netif_ip4_gw(netif)); })) {
        routerWatch.joined(now, packetsIn.load());  // nobody to ask
    }
    return what == Do::Lost;
}

// The network was joined, and is gone.
void lost(uint32_t now) {
    sta = StaState::Waiting;
    staNextTryMs = now + kReconnectAfterLossMs;
    staAsked = true;
    staProblem = "Connection lost; reconnecting.";
}

void handleSta(uint32_t now) {
    if (!applied.staEnabled) return;

    // Also while it waits or searches: Arduino makes a try of its own after the first one that failed since the start
    // (STA.cpp), also without setAutoReconnect. And an address can change while it is connected.
    const bool gotIp = evGotIp.exchange(false) && sta != StaState::Off;
    if (gotIp && dash::overlapsOwnWifi(asNumber(WiFi.localIP()), asNumber(WiFi.subnetMask()))) {
        // Its devices could not be told from phones on the own Wi-Fi, which need no password.
        WiFi.disconnect(false, false);
        staLoginFailures = 0;
        joinFailed(now, "This network uses the same addresses as the dashboard's own Wi-Fi (192.168.4.x), so the "
                        "dashboard cannot stay on it. Choose other addresses in the router.",
                   dash::kJoinAgainMs);
    } else if (gotIp) {
        const std::string ip = WiFi.localIP().toString().c_str();
        app::logf("[wifi] %s '%s' as %s (channel %d, %d dBm)", sta == StaState::Connected ? "still on" : "joined", current.ssid.c_str(), ip.c_str(),
                  int(WiFi.channel()), int(WiFi.RSSI()));
        sta = StaState::Connected;
        wanted.clear();
        failedSsid.clear();
        staLoginFailures = 0;
        staFailures = 0;
        staProblem.clear();
        watchRouter(now);
        last_channel::keep(uint8_t(WiFi.channel()));
    }
    // Both at once: which of them was the last?
    if (evDisconnected.exchange(false) && !(gotIp && WiFi.isConnected())) {
        const int reason = evReason.load();
        // After the first connection that fails or is lost since the start Arduino tries again at once by itself (STA.cpp): a try
        // of our own would break that one off.
        static bool arduinoTries = true;
        const bool itTries = reason != WIFI_REASON_ASSOC_LEAVE && std::exchange(arduinoTries, false);
        if (sta == StaState::Connected) {
            app::logf("[wifi] lost '%s' (reason %d)", current.ssid.c_str(), reason);
            lost(now);
        } else if (sta == StaState::Connecting && reason != WIFI_REASON_ASSOC_LEAVE) {
            if (itTries) {
                staTryStartMs = now;
                app::logf("[wifi] '%s': reason %d; trying again at once", current.ssid.c_str(), reason);
            } else {
                joinFailed(now, reason);
            }
        }
    }
    if (sta == StaState::Connected && routerGone(now)) {
        app::logf("[wifi] lost '%s': nothing comes in any more; joining again", current.ssid.c_str());
        WiFi.disconnect(false, false);
        lost(now);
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
    if (!apOn) return;
    apTimer.update(now, phonesOnAp() > 0 || applied.apPasswordNew);  // someone is using it, or is about to
    if (applied.apMode != dash::ApMode::Timeout || apTimer.leftMs(now, applied.apMinutes) > 0) return;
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

void updateStatus(uint32_t now) {
    Status s;
    s.apOn = apOn;
    s.apSsid = applied.apSsid;
    s.apIp = apIp().toString().c_str();
    s.apClients = uint8_t(phonesOnAp());
    if (apOn && applied.apMode == dash::ApMode::Timeout) {
        const uint32_t left = apTimer.leftMs(now, applied.apMinutes);
        s.apOffInS = left > 0 ? (left + 999) / 1000 : 1;
    }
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

// Makes `next` the settings that every task sees.
void publish(const dash::WifiConfig& next) {
    Lock l;
    if (settings.page != next.page) accessChanges.fetch_add(1);
    if (!next.apPasswordNew) {
        shownPassword.store(0);
    } else if (shownPassword.load() == 0 || settings.apSsid != next.apSsid || settings.apPassword != next.apPassword) {
        static uint32_t count = 0;
        shownPassword.store(++count);
    }
    settings = next;
}

// Lets `change(settings, err)` change the settings, saves them and has the net task apply them.
template <class Change>
bool changeSettings(Change change, std::string& err) {
    if (mutex == nullptr) {
        err = "Wi-Fi is not running.";
        return false;
    }
    app::Lock one(changeMutex);
    dash::WifiConfig next = config();
    if (!change(next, err)) return false;
    if (!saveSettings(next)) {
        err = "The settings could not be saved.";
        return false;
    }
    publish(next);
    applySoon();
    return true;
}

void makeNewPassword() {
    std::string err;
    const auto change = [](dash::WifiConfig& cfg, std::string&) {
        cfg.newApPassword(esp_random);
        return true;
    };
    app::logf("[wifi] %s", changeSettings(change, err) ? "new password for the access point" : err.c_str());
}

// A phone is on the access point with the password that the dashboard made: the screen does not
// have to show it any more.
void passwordUsed() {
    app::Lock one(changeMutex);
    dash::WifiConfig next = config();
    if (next.apPassword != applied.apPassword) return;  // there is another one already
    applied.apPasswordNew = next.apPasswordNew = false;
    if (!saveByItself(next)) app::logf("[wifi] not saved that the password is in use: the next start shows it again");
    publish(next);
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
    if (mutex == nullptr) {
        changeMutex = xSemaphoreCreateMutex();
        mutex = xSemaphoreCreateMutex();
    }
    dash::WifiConfig cfg = loadSettings();
    const uint32_t now = millis();
    apTimer.start(now);
    WiFi.persistent(false);  // settings live in wifi.json, not in the Wi-Fi NVS
    WiFi.setAutoReconnect(false);
    // No modem sleep: the dashboard runs on the car's power, and asleep the radio only hears
    // the router at each beacon, which adds delay to every answer and on a weak signal makes
    // downloads and the web page stall. Applied when the station starts.
    WiFi.setSleep(false);
    WiFi.setHostname(cfg.hostname.c_str());
    // A home network can come from more than one box (a repeater, a mesh). Arduino takes the first one it hears: that can be
    // the one far away, over which no page loads. So it listens on every channel first, and takes the strongest.
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
    WiFi.onEvent(onEvent);
    const bool newPassword = cfg.hasDefaultPassword();
    // A file of firmware up to 0.9.1: its secret for the page is not used any more (parseWifiConfig), so
    // every device logs in once more.
    const bool firstDevices = cfg.page.hasPassword() && cfg.page.devices.empty();
    if (newPassword || firstDevices) {
        WiFi.mode(WIFI_STA);  // esp_random() can be foretold while the radio is off
        if (newPassword) cfg.newApPassword(esp_random);
        if (firstDevices) cfg.page.devices = newDevices();
        const char* const failed = saveByItself(cfg) ? "" : ". It could not be saved: the next start makes another one";
        if (newPassword) app::logf("[wifi] the access point has a password of its own now: see the screen%s", failed);
        if (firstDevices) app::logf("[wifi] every device has to log in to the page once more%s", failed);
    }
    publish(cfg);
    apply(cfg, now, true);
    started = true;
    updateStatus(now);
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
    if (passwordRequested.exchange(false)) makeNewPassword();
    if (evPhoneJoined.exchange(false) && applied.apPasswordNew && phonesOnAp() > 0) passwordUsed();
    handleSta(now);
    if (!apOn && apRetry.failing() && apRetry.attemptDue(now)) startAp(applied);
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
    // First on a copy: a new password for the page takes seconds, and the net task must not wait for
    // changeMutex that long.
    dash::PageAccess made;
    const auto make = [&made](const std::string& password, dash::PageAccess& out) {
        if (!setPagePassword(password, out)) return false;
        made = out;
        return true;
    };
    dash::WifiConfig trial = config();
    if (!dash::applyWifiChange(trial, json, len, make, err)) return false;

    const auto use = [&made](const std::string&, dash::PageAccess& out) {
        const bool open = out.open;
        out = made;
        out.open = open;
        return true;
    };
    return changeSettings(
        [&](dash::WifiConfig& cfg, std::string& problem) { return dash::applyWifiChange(cfg, json, len, use, problem); },
        err);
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

bool logOutEveryDevice(std::string& err) {
    return changeSettings(
        [](dash::WifiConfig& cfg, std::string& problem) {
            if (!cfg.page.hasPassword()) {
                problem = "The page has no password yet.";
                return false;
            }
            cfg.page.devices = newDevices();
            return true;
        },
        err);
}

bool resetToDefaults(std::string& err) {
    return changeSettings(
        [](dash::WifiConfig& cfg, std::string&) {
            cfg = dash::WifiConfig{};
            cfg.newApPassword(esp_random);
            return true;
        },
        err);
}

void requestNewPassword() { passwordRequested.store(true); }

uint32_t passwordToShow() { return shownPassword.load(); }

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
