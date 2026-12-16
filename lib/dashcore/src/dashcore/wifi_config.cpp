#include "wifi_config.h"

#include <ArduinoJson.h>

#include "json_doc.h"

namespace dash {
namespace {

bool printable(const std::string& s) {
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F) return false;
    }
    return true;
}

bool hostnameOk(const std::string& s) {
    if (s.empty() || s.size() > 32 || s.front() == '-' || s.back() == '-') return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool readMode(JsonVariantConst v, ApMode& out) {
    const char* s = v.as<const char*>();
    if (s == nullptr) return false;
    if (std::string(s) == "always") out = ApMode::Always;
    else if (std::string(s) == "timeout") out = ApMode::Timeout;
    else return false;
    return true;
}

// A text of the JSON into `out`; anything else leaves it as it was.
void readText(JsonVariantConst v, std::string& out) {
    if (v.is<const char*>()) out = v.as<const char*>();
}

}  // namespace

const char* apModeName(ApMode m) { return m == ApMode::Timeout ? "timeout" : "always"; }

std::string checkWifiConfig(const WifiConfig& cfg) {
    if (cfg.apSsid.empty() || cfg.apSsid.size() > 32 || !printable(cfg.apSsid)) {
        return "The dashboard's network name must be 1 to 32 characters.";
    }
    if (cfg.apPassword.size() < 8 || cfg.apPassword.size() > 63 || !printable(cfg.apPassword)) {
        return "The dashboard's Wi-Fi password must be 8 to 63 characters.";
    }
    if (cfg.apMinutes < 1 || cfg.apMinutes > 240) {
        return "The access point time must be 1 to 240 minutes.";
    }
    if (cfg.staEnabled && (cfg.staSsid.empty() || cfg.staSsid.size() > 32)) {
        return "Enter the name of the network to join (up to 32 characters).";
    }
    if (cfg.staSsid.size() > 32) return "The network name can have at most 32 characters.";
    if (cfg.staPassword.size() > 64) return "The network password can have at most 64 characters.";
    if (!cfg.staPassword.empty() && cfg.staPassword.size() < 8) {
        return "A Wi-Fi password has at least 8 characters (leave it empty for an open network).";
    }
    if (cfg.page.open && !cfg.page.hasPassword()) {
        return "Choose a password for the page before you open it on another network.";
    }
    if (cfg.page.open && cfg.staEnabled && cfg.staPassword.empty()) {
        return "The page cannot be open on a network without a Wi-Fi password: anybody can join it.";
    }
    if (!hostnameOk(cfg.hostname)) {
        return "The host name may only use a-z, 0-9 and '-' (up to 32 characters).";
    }
    return "";
}

bool parseWifiConfig(const char* json, size_t len, WifiConfig& out, std::string& err) {
    JsonDocument doc;
    if (!parseJsonFile(doc, json, len, "wifi.json", kWifiSchema, err)) return false;
    JsonObjectConst root = doc.as<JsonObjectConst>();
    WifiConfig cfg;
    JsonObjectConst ap = root["ap"];
    readText(ap["ssid"], cfg.apSsid);
    readText(ap["password"], cfg.apPassword);
    readMode(ap["mode"], cfg.apMode);
    if (ap["minutes"].is<int>()) cfg.apMinutes = uint16_t(ap["minutes"].as<int>());
    JsonObjectConst sta = root["sta"];
    cfg.staEnabled = sta["enabled"] | false;
    readText(sta["ssid"], cfg.staSsid);
    readText(sta["password"], cfg.staPassword);
    JsonObjectConst page = root["page"];
    cfg.page.open = page["open"] | false;
    readText(page["salt"], cfg.page.salt);
    readText(page["hash"], cfg.page.hash);
    cfg.page.rounds = page["rounds"] | 0u;
    readText(page["key"], cfg.page.key);
    // Never open without its locks; and not a reason to refuse the file, which would bring the
    // default Wi-Fi password back.
    if (!cfg.page.hasPassword() || (cfg.staEnabled && cfg.staPassword.empty())) cfg.page.open = false;
    readText(root["hostname"], cfg.hostname);

    const std::string problem = checkWifiConfig(cfg);
    if (!problem.empty()) {
        err = "wifi.json: " + problem;
        return false;
    }
    out = cfg;
    return true;
}

std::string serializeWifiConfig(const WifiConfig& cfg) {
    JsonDocument doc;
    doc["schema"] = kWifiSchema;
    JsonObject ap = doc["ap"].to<JsonObject>();
    ap["ssid"] = cfg.apSsid;
    ap["password"] = cfg.apPassword;
    ap["mode"] = apModeName(cfg.apMode);
    ap["minutes"] = cfg.apMinutes;
    JsonObject sta = doc["sta"].to<JsonObject>();
    sta["enabled"] = cfg.staEnabled;
    sta["ssid"] = cfg.staSsid;
    sta["password"] = cfg.staPassword;
    JsonObject page = doc["page"].to<JsonObject>();
    page["open"] = cfg.page.open;
    if (cfg.page.hasPassword()) {
        page["salt"] = cfg.page.salt;
        page["hash"] = cfg.page.hash;
        page["rounds"] = cfg.page.rounds;
        page["key"] = cfg.page.key;
    }
    doc["hostname"] = cfg.hostname;
    std::string out;
    serializeJsonPretty(doc, out);
    out.push_back('\n');
    return out;
}

bool applyWifiChange(WifiConfig& cfg, const char* json, size_t len, SetPagePassword setPagePassword,
                     std::string& err) {
    JsonDocument doc;
    DeserializationError e = deserializeJson(doc, json, len);
    if (e || !doc.is<JsonObjectConst>()) {
        err = "The settings could not be read.";
        return false;
    }
    WifiConfig next = cfg;
    JsonObjectConst ap = doc["ap"];
    if (!ap.isNull()) {
        readText(ap["ssid"], next.apSsid);
        readText(ap["password"], next.apPassword);
        if (!ap["mode"].isNull() && !readMode(ap["mode"], next.apMode)) {
            err = "Unknown access point mode.";
            return false;
        }
        if (!ap["minutes"].isNull()) {
            if (!ap["minutes"].is<int>()) {
                err = "The access point time must be a number of minutes.";
                return false;
            }
            const int m = ap["minutes"].as<int>();
            next.apMinutes = uint16_t(m < 0 ? 0 : (m > 65535 ? 65535 : m));
        }
    }
    JsonObjectConst sta = doc["sta"];
    if (!sta.isNull()) {
        if (sta["enabled"].is<bool>()) next.staEnabled = sta["enabled"].as<bool>();
        readText(sta["ssid"], next.staSsid);
        if (next.staSsid != cfg.staSsid) next.staPassword.clear();  // other network, other password
        readText(sta["password"], next.staPassword);
    }
    JsonObjectConst page = doc["page"];
    if (!page.isNull()) {
        if (page["open"].is<bool>()) next.page.open = page["open"].as<bool>();
        std::string password;
        readText(page["password"], password);
        if (!password.empty()) {
            if (password.size() < kMinPagePassword || password.size() > kMaxPagePassword) {
                err = "The password for the page must be 8 to 64 characters.";
                return false;
            }
            if (!setPagePassword(password, next.page)) {
                err = "The password could not be saved.";
                return false;
            }
        }
    }
    readText(doc["hostname"], next.hostname);
    const std::string problem = checkWifiConfig(next);
    if (!problem.empty()) {
        err = problem;
        return false;
    }
    cfg = next;
    return true;
}

}  // namespace dash
