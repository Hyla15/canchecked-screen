// System API: device information, Wi-Fi settings and scan, update state, demo mode,
// restart and the clock.

#include <Arduino.h>
#include <LittleFS.h>
#include <esp_heap_caps.h>
#include <esp_idf_version.h>
#include <esp_system.h>

#include <cmath>

#include "app/app_state.h"
#include "app/crash_report.h"
#include "app/firmware_info.h"
#include "app/own_heat.h"
#include "app/runtime.h"
#include "app/safe_mode.h"
#include "clock/wallclock.h"
#include "coded_request.h"
#include "dashcore/page_session.h"
#include "dashcore/request_guard.h"
#include "http.h"
#include "net/page_password.h"
#include "net/wifi_manager.h"
#include "ota/online_update.h"
#include "ota/ota.h"
#include "server.h"
#include "storage/fs_start.h"
#include "storage/fs_util.h"

namespace web {
namespace {

void putWifiStatus(JsonObject o) {
    const net::Status s = net::status();
    JsonObject ap = o["ap"].to<JsonObject>();
    ap["on"] = s.apOn;
    ap["ssid"] = s.apSsid;
    ap["ip"] = s.apIp;
    ap["clients"] = s.apClients;
    ap["offInS"] = s.apOffInS;
    JsonObject sta = o["sta"].to<JsonObject>();
    sta["enabled"] = s.staEnabled;
    sta["state"] = net::staStateName(s.sta);
    sta["ssid"] = s.staSsid;
    sta["ip"] = s.staIp;
    sta["rssi"] = s.staRssi;
    sta["problem"] = s.staProblem;
    sta["retryInS"] = s.staRetryInS;
    sta["waitsForPhones"] = s.staWaitsForPhones;
    o["channel"] = s.channel;
    o["hostname"] = s.hostname;
}

// Why the dashboard last started: tells a crash or a power dip from a normal restart.
const char* resetName(esp_reset_reason_t r) {
    switch (r) {
        case ESP_RST_POWERON: return "powerOn";
        case ESP_RST_SW: return "restart";
        case ESP_RST_PANIC: return "crash";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT: return "watchdog";
        case ESP_RST_BROWNOUT: return "brownout";
        case ESP_RST_EXT:
        case ESP_RST_USB:
        case ESP_RST_JTAG: return "resetPin";
        default: return "other";
    }
}

esp_err_t getInfo(httpd_req_t* req) {
    JsonDocument doc;
    JsonObject fw = doc["firmware"].to<JsonObject>();
    fw["version"] = fwinfo::version();
    fw["built"] = fwinfo::buildDate();
    fw["web"] = pageBuild();
    fw["idf"] = esp_get_idf_version();
    fw["arduino"] = ESP_ARDUINO_VERSION_STR;
    JsonObject dev = doc["device"].to<JsonObject>();
    dev["chip"] = ESP.getChipModel();
    dev["uptimeS"] = millis() / 1000;
    dev["reset"] = resetName(esp_reset_reason());
    dev["crashesInARow"] = app::crashesInARow();
    dev["safeMode"] = app::safeMode();
    if (app::safeMode()) {
        dev["safeReason"] = app::safeModeReason();
        dev["safeNoValues"] = app::safeStage() >= dash::SafeStage::NoValues;
    }
    if (app::runtime()->screenUnread) dev["screenUnread"] = true;
    dev["crashReport"] = !app::crashReport().text.empty();
    dev["heapFree"] = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    dev["heapMin"] = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    dev["psramFree"] = ESP.getFreePsram();
    // Of the display itself. Not among the values: it says nothing about the engine.
    const float own = app::ownHeat();
    if (std::isfinite(own)) dev["ownTempC"] = std::lround(own);
    dev["fsUsed"] = storage::usedToShow();
    dev["fsTotal"] = storage::totalBytes();
    dev["storage"] = dash::storageStartName(storage::started());
    const auto rt = app::runtime();
    JsonObject profile = doc["profile"].to<JsonObject>();
    profile["loaded"] = rt->hasProfile();
    profile["fromSeed"] = rt->profileFromSeed;
    profile["problem"] = rt->profileProblem;
    doc["demo"] = app::requests.demo.load();
    doc["live"] = liveKey();
    putWifiStatus(doc["wifi"].to<JsonObject>());
    return sendJson(req, doc);
}

esp_err_t getWifi(httpd_req_t* req) {
    const dash::WifiConfig c = net::config();
    JsonDocument doc;
    JsonObject set = doc["settings"].to<JsonObject>();
    JsonObject ap = set["ap"].to<JsonObject>();
    ap["ssid"] = c.apSsid;
    ap["mode"] = dash::apModeName(c.apMode);
    ap["minutes"] = c.apMinutes;
    JsonObject sta = set["sta"].to<JsonObject>();
    sta["enabled"] = c.staEnabled;
    JsonArray networks = sta["networks"].to<JsonArray>();
    for (const dash::WifiNetwork& n : c.networks) {
        JsonObject o = networks.add<JsonObject>();
        o["ssid"] = n.ssid;
        o["hasPassword"] = !n.password.empty();
    }
    JsonObject page = set["page"].to<JsonObject>();
    page["open"] = c.page.open;
    page["hasPassword"] = c.page.hasPassword();
    set["hostname"] = c.hostname;
    doc["ownWifi"] = onOwnWifi(req);  // elsewhere not all of these can be changed
    putWifiStatus(doc["status"].to<JsonObject>());
    return sendJson(req, doc);
}

// The count of wrong passwords: server task only.
dash::LoginLimit loginLimit;

// POST /api/login/challenge: a one-time challenge for logging in, with what the page needs to
// answer it without sending the password (dash::loginProof). The salt is no secret: without the
// password it is of no use.
esp_err_t postLoginChallenge(httpd_req_t* req) {
    const dash::PageAccess page = net::config().page;
    if (!page.hasPassword()) return sendError(req, "409 Conflict", "The page has no password yet.");
    JsonDocument doc;
    doc["ok"] = true;
    doc["challenge"] = coded::newChallenge();
    doc["salt"] = page.salt;
    doc["rounds"] = page.rounds;
    return sendJson(req, doc);
}

// POST /api/login {"challenge":"...","proof":"..."}: logs a device in on another network than the
// dashboard's own. It gets dash::PageAccess::devices, with which it works out its secret
// (dash::deviceSecret); the secret itself is never sent. On the own Wi-Fi nobody has to log in, and
// nothing is checked or counted. Wrong passwords count: after five in a row every try is refused
// for a minute.
esp_err_t postLogin(httpd_req_t* req) {
    if (onOwnWifi(req)) return sendOk(req);
    JsonDocument body;
    if (!readJson(req, body, 512)) return ESP_OK;
    const std::string challenge = body["challenge"] | "";
    const std::string proof = body["proof"] | "";
    if (challenge.empty() || proof.empty()) {
        // A page of version 0.9.1 or older, which asks for a key.
        return sendError(req, "400 Bad Request", "This page is older than the dashboard's software: reload it.");
    }
    const uint32_t wait = loginLimit.waitMs(millis());
    if (wait > 0) {
        return sendError(req, "429 Too Many Requests",
                         "Too many wrong passwords. Try again in " + std::to_string((wait + 999) / 1000) + " s.");
    }
    if (!coded::challengeIsOpen(challenge)) {
        return sendError(req, "409 Conflict", "Logging in took too long. Try again.");
    }
    const dash::PageAccess page = net::config().page;
    if (!dash::sameSecret(proof, dash::loginProof(net::hmacSha256, page, challenge))) {
        loginLimit.wrong(millis());
        app::logf("[web] wrong password for the page");
        return sendError(req, "403 Forbidden", "That is not the password.");
    }
    coded::useChallenge(challenge);
    loginLimit.right();
    JsonDocument doc;
    doc["ok"] = true;
    doc["devices"] = page.devices;
    return sendJson(req, doc);
}

// POST /api/session {"challenge":"...","proof":"..."}: starts a session for a tab of a device that has
// logged in (dash::sessionProof), after a refusal that came with the challenge (sendLocked). Not
// limited: see dash::LoginLimit.
esp_err_t postSession(httpd_req_t* req) {
    if (onOwnWifi(req)) return sendOk(req);
    JsonDocument body;
    if (!readJson(req, body, 512)) return ESP_OK;
    const std::string challenge = body["challenge"] | "";
    if (!coded::challengeIsOpen(challenge)) return sendNeedsSession(req);
    const std::string session = coded::startSession(challenge, body["proof"] | "");
    if (session.empty()) return sendLocked(req, "401 Unauthorized", "login", "Log in again.");
    JsonDocument doc;
    doc["ok"] = true;
    doc["session"] = session;
    return sendJson(req, doc);
}

// On another network than the dashboard's own, a change with a password, of the dashboard's own
// Wi-Fi or of who may open the page is refused: see dash::wifiChangeNeedsOwnWifi.
esp_err_t putWifi(httpd_req_t* req) {
    std::string body;
    if (!readBody(req, body, 2048)) return ESP_OK;
    if (!onOwnWifi(req) && dash::wifiChangeNeedsOwnWifi(body.data(), body.size())) {
        return sendError(req, "403 Forbidden",
                         "Passwords, the dashboard's own Wi-Fi, its name and who may open this page can only be "
                         "changed on the dashboard's own Wi-Fi.");
    }
    std::string err;
    if (!net::change(body.data(), body.size(), err)) return sendError(req, "400 Bad Request", err);
    return sendOk(req);
}

// POST /api/wifi/logout: every device on another network logs in again; the page's password
// stays. Only on the dashboard's own Wi-Fi (dash::onlyOnOwnWifi).
esp_err_t postLogOut(httpd_req_t* req) {
    std::string err;
    if (!net::logOutEveryDevice(err)) return sendError(req, "409 Conflict", err);
    app::logf("[web] every device logged out of the page");
    return sendOk(req);
}

// POST /api/wifi/join {"ssid":"..."}: to this network of the list now.
esp_err_t postJoin(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body, 512)) return ESP_OK;
    std::string err;
    if (!net::join(body["ssid"] | "", err)) return sendError(req, "404 Not Found", err);
    return sendOk(req);
}

esp_err_t postScan(httpd_req_t* req) {
    net::requestScan();
    return sendOk(req);
}

esp_err_t getScan(httpd_req_t* req) {
    bool running = false;
    uint32_t ageMs = 0;
    const auto list = net::scanResults(running, ageMs);
    JsonDocument doc;
    doc["running"] = running;
    doc["ageS"] = ageMs / 1000;
    JsonArray nets = doc["networks"].to<JsonArray>();
    for (const net::ScanEntry& e : list) {
        JsonObject o = nets.add<JsonObject>();
        o["ssid"] = e.ssid;
        o["rssi"] = e.rssi;
        o["open"] = e.open;
    }
    return sendJson(req, doc);
}

esp_err_t getUpdate(httpd_req_t* req) {
    JsonDocument doc;
    ota::describe(doc.to<JsonObject>());
    online::describe(doc["online"].to<JsonObject>());
    doc["ownWifi"] = onOwnWifi(req);  // a file is only installed from there (dash::checkRequest)
    return sendJson(req, doc);
}

// POST /api/update/check: look for a new release on GitHub now.
esp_err_t postUpdateCheck(httpd_req_t* req) {
    std::string error;
    if (!online::requestCheck(error)) return sendError(req, "409 Conflict", error);
    return sendOk(req);
}

// POST /api/update/install {"version":"0.4.0"}: download and install the release that the
// last check found. The user has agreed twice on the page before this is sent.
esp_err_t postUpdateInstall(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body, 256)) return ESP_OK;
    const std::string version = body["version"] | "";
    std::string error;
    if (version.empty() || !online::requestInstall(version, error)) {
        return sendError(req, "409 Conflict", version.empty() ? "Which version?" : error);
    }
    return sendOk(req);
}

esp_err_t deleteUpdateLast(httpd_req_t* req) {
    ota::clearLast();
    return sendOk(req);
}

// The report of the last crash as text. The copy of the memory it comes from is gone by now.
esp_err_t getCrash(httpd_req_t* req) {
    const app::CrashReport r = app::crashReport();
    if (r.text.empty()) return sendError(req, "404 Not Found", "There is no crash report.");
    JsonDocument doc;
    doc["version"] = r.version;
    doc["text"] = r.text;
    return sendJson(req, doc);
}

esp_err_t deleteCrash(httpd_req_t* req) {
    app::clearCrashReport();
    return sendOk(req);
}

esp_err_t postDemo(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body)) return ESP_OK;
    if (!body["on"].is<bool>()) return sendError(req, "400 Bad Request", "Give on: true or false.");
    app::requests.demo.store(body["on"].as<bool>());
    return sendOk(req);
}

void putTime(JsonDocument& doc) {
    const wallclock::Status s = wallclock::status();
    doc["valid"] = s.valid;
    if (s.valid) doc["now"] = s.epochMs;
    doc["source"] = wallclock::sourceName(s.source);
    doc["setAgoS"] = s.setAgoS;
    doc["zone"] = s.zone;
    doc["tz"] = s.tz;
    doc["rtc"] = s.rtcFound;
    doc["rtcKept"] = s.rtcKept;
}

esp_err_t getTime(httpd_req_t* req) {
    JsonDocument doc;
    putTime(doc);
    return sendJson(req, doc);
}

// POST /api/time {"now": <ms since 1970, UTC>, "tz": "CET-1CEST,M3.5.0,M10.5.0/3",
// "zone": "Europe/Amsterdam"}: the phone's clock. Answers like GET.
esp_err_t postTime(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body, 512)) return ESP_OK;
    if (!body["now"].is<int64_t>()) return sendError(req, "400 Bad Request", "Give now: milliseconds since 1970.");
    std::string error;
    if (!wallclock::setFromPhone(body["now"].as<int64_t>(), body["tz"] | "", body["zone"] | "", error)) {
        return sendError(req, "400 Bad Request", error);
    }
    JsonDocument doc;
    putTime(doc);
    return sendJson(req, doc);
}

esp_err_t postRestart(httpd_req_t* req) {
    if (ota::uploading()) return sendError(req, "409 Conflict", "An update is being received.");
    app::requestRestart(1000);
    return sendOk(req);
}

// POST /api/storage/erase {"erase": true}: formats a storage that cannot be opened, and restarts.
// The user has been asked on the page before this is sent.
esp_err_t postEraseStorage(httpd_req_t* req) {
    JsonDocument body;
    if (!readJson(req, body, 64)) return ESP_OK;
    if (body["erase"] != true) return sendError(req, "400 Bad Request", "Give erase: true. Everything in the storage is lost.");
    if (ota::uploading()) return sendError(req, "409 Conflict", "An update is being received.");
    std::string error;
    if (!storage::erase(error)) return sendError(req, storage::ready() ? "409 Conflict" : "500 Internal Server Error", error);
    app::logf("[storage] erased, as asked on the web page");
    app::requestRestart(1000);
    return sendOk(req);
}

}  // namespace

void registerSystemApi(httpd_handle_t s) {
    route(s, "/api/info", HTTP_GET, getInfo);
    routeWithContent(s, dash::kLoginRoute, HTTP_POST, postLogin);
    route(s, dash::kChallengeRoute, HTTP_POST, postLoginChallenge);
    routeWithContent(s, dash::kSessionRoute, HTTP_POST, postSession);
    route(s, "/api/wifi", HTTP_GET, getWifi);
    routeWithContent(s, "/api/wifi", HTTP_PUT, putWifi);
    routeWithContent(s, "/api/wifi/join", HTTP_POST, postJoin);
    route(s, dash::kLogOutRoute, HTTP_POST, postLogOut);
    route(s, "/api/wifi/scan", HTTP_POST, postScan);
    route(s, "/api/wifi/scan", HTTP_GET, getScan);
    route(s, "/api/update", HTTP_GET, getUpdate);
    route(s, "/api/update/last", HTTP_DELETE, deleteUpdateLast);
    route(s, "/api/update/check", HTTP_POST, postUpdateCheck);
    routeWithContent(s, "/api/update/install", HTTP_POST, postUpdateInstall);
    route(s, "/api/crash", HTTP_GET, getCrash);
    route(s, "/api/crash", HTTP_DELETE, deleteCrash);
    routeWithContent(s, "/api/demo", HTTP_POST, postDemo);
    route(s, "/api/restart", HTTP_POST, postRestart);
    routeWithContent(s, dash::kEraseRoute, HTTP_POST, postEraseStorage);
    route(s, "/api/time", HTTP_GET, getTime);
    routeWithContent(s, "/api/time", HTTP_POST, postTime);
}

}  // namespace web
