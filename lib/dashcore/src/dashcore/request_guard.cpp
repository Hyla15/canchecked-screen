#include "request_guard.h"

#include <ArduinoJson.h>

#include <cstddef>

#include "ms_time.h"

namespace dash {
namespace {

char lower(char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c; }

std::string trimLower(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
    std::string out;
    out.reserve(b - a);
    for (size_t i = a; i < b; ++i) out.push_back(lower(s[i]));
    return out;
}

}  // namespace

bool isApiContentType(const std::string& contentType) {
    const size_t semi = contentType.find(';');
    const std::string type = trimLower(contentType.substr(0, semi));
    return type == "application/json" || type == "application/octet-stream";
}

bool isOwnHost(const std::string& hostHeader, const std::string& hostname) {
    std::string host = trimLower(hostHeader);
    if (host.empty()) return true;
    const size_t colon = host.find(':');
    if (colon != std::string::npos) host.resize(colon);
    if (!host.empty() && host.back() == '.') host.pop_back();  // "mx5dash.local."
    if (host == "192.168.4.1") return true;
    const std::string name = trimLower(hostname);
    return !name.empty() && (host == name || host == name + ".local");
}

bool onOwnWifi(uint32_t local, uint32_t peer) {
    return local == kOwnWifiAddress && (peer & kOwnWifiMask) == (kOwnWifiAddress & kOwnWifiMask);
}

bool overlapsOwnWifi(uint32_t address, uint32_t mask) {
    const uint32_t both = mask & kOwnWifiMask;
    return address != 0 && (address & both) == (kOwnWifiAddress & both);
}

bool sameSecret(const std::string& given, const std::string& expected) {
    if (expected.empty() || given.size() != expected.size()) return false;
    unsigned char differs = 0;
    for (size_t i = 0; i < expected.size(); ++i) {
        differs = static_cast<unsigned char>(differs | (given[i] ^ expected[i]));
    }
    return differs == 0;
}

Verdict checkRequest(const ApiRequest& req, const WifiConfig& wifi) {
    if (req.ownWifi) {
        if (!isOwnHost(req.host, wifi.hostname)) return Verdict::WrongHost;
    } else if (!wifi.page.open) {
        return Verdict::Closed;
    }
    if (req.change && !isApiContentType(req.contentType)) return Verdict::WrongType;
    if (!req.ownWifi) {
        if (req.change && req.route == "/api/login") return Verdict::Allow;
        if (!sameSecret(req.key, wifi.page.key)) return Verdict::NeedsLogin;
    }
    const bool installs = req.route == "/api/update" || req.route == "/api/update/install" ||
                          req.route == "/api/update/previous";
    if (req.change && installs && wifi.apPassword == kDefaultApPassword) return Verdict::DefaultPassword;
    return Verdict::Allow;
}

ElsewhereNeeds wifiChangeNeeds(const char* json, size_t len) {
    JsonDocument doc;
    if (deserializeJson(doc, json, len)) return ElsewhereNeeds::Nothing;  // changes nothing either
    JsonObjectConst root = doc.as<JsonObjectConst>();
    if (!root["page"].isNull()) return ElsewhereNeeds::OwnWifi;
    if (!root["ap"].isNull() || !root["hostname"].isNull()) return ElsewhereNeeds::PagePassword;
    return ElsewhereNeeds::Nothing;
}

uint32_t LoginLimit::waitMs(uint32_t nowMs) {
    if (wrong_ < kTries) return 0;
    const uint32_t age = msAge(nowMs, lastMs_);
    if (age < kPauseMs) return kPauseMs - age;
    wrong_ = 0;
    return 0;
}

void LoginLimit::wrong(uint32_t nowMs) {
    ++wrong_;
    lastMs_ = nowMs;
}

}  // namespace dash
