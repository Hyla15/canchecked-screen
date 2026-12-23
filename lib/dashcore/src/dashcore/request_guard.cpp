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

std::string pagePolicy(const std::string& hostHeader) {
    // A name or an IPv4 address with a port; anything else could add to the policy.
    bool plain = !hostHeader.empty() && hostHeader.size() <= 100;
    for (const char c : hostHeader) {
        plain = plain && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
                          c == '-' || c == ':');
    }
    return "default-src 'none'; script-src 'self'; style-src 'self'; img-src data:; connect-src 'self'" +
           (plain ? " ws://" + hostHeader : std::string()) +
           "; base-uri 'none'; form-action 'none'; frame-ancestors 'none'";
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
        if (req.change && (req.route == kLoginRoute || req.route == kChallengeRoute || req.route == kSessionRoute)) {
            return Verdict::Allow;
        }
        switch (req.code) {
            case CodeState::None: return Verdict::NeedsLogin;
            case CodeState::Unknown: return Verdict::NeedsSession;
            case CodeState::Repeated: return Verdict::Repeated;
            case CodeState::Right: break;
        }
        if (req.change && onlyOnOwnWifi(req.route)) return Verdict::OwnWifiOnly;
    }
    if (req.change && !req.storage && !worksWithoutStorage(req.route)) return Verdict::NoStorage;
    return Verdict::Allow;
}

bool onlyOnOwnWifi(const std::string& route) {
    return route == kFirmwareRoute || route == kLogOutRoute || route == kEraseRoute;
}

bool worksWithoutStorage(const std::string& route) {
    for (const char* r : {kEraseRoute, kFirmwareRoute, kLoginRoute, kChallengeRoute, kSessionRoute, "/api/restart",
                          "/api/time", "/api/demo", "/api/page", "/api/nav", "/api/preview", "/api/frames/reset",
                          "/api/wifi/scan", "/api/crash", "/api/update/check"}) {
        if (route == r) return true;
    }
    return false;
}

bool wifiChangeNeedsOwnWifi(const char* json, size_t len) {
    JsonDocument doc;
    if (deserializeJson(doc, json, len)) return false;  // changes nothing either
    JsonObjectConst root = doc.as<JsonObjectConst>();
    if (!root["page"].isNull() || !root["ap"].isNull() || !root["hostname"].isNull()) return true;
    for (JsonObjectConst n : root["sta"]["networks"].as<JsonArrayConst>()) {
        if (!n["password"].isNull()) return true;
    }
    return false;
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

bool HeadPace::goesOn(int conn, uint32_t nowMs) {
    if (conn != conn_ || bytes_ >= kEnough) {
        conn_ = conn;
        sinceMs_ = nowMs;
        bytes_ = 0;
    }
    return !msElapsed(nowMs, sinceMs_, kMostMs);
}

}  // namespace dash
