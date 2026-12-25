#include "server.h"

#include <Arduino.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <lwip/sockets.h>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

#include "app/app_state.h"
#include "app/runtime.h"
#include "app/safe_mode.h"
#include "coded_request.h"
#include "dashcore/ms_time.h"
#include "dashcore/request_guard.h"
#include "generated/web_assets.h"
#include "http.h"
#include "net/page_password.h"
#include "net/wifi_manager.h"
#include "ota/online_update.h"
#include "ota/ota.h"
#include "storage/fs_start.h"

namespace web {
namespace {

constexpr uint32_t kLivePeriodMs = 100;
// While firmware is being written (an upload or an online update): the Update page shows no
// values, and on a weak Wi-Fi the download needs the airtime more than ten messages a second.
constexpr uint32_t kLiveDuringUpdateMs = 1000;
constexpr size_t kMaxSockets = 10;  // LWIP has 16; the server needs 3 for itself
constexpr size_t kMaxWsMessage = 256;

httpd_handle_t server = nullptr;
std::atomic<uint32_t> started{0};
std::atomic<bool> liveQueued{false};
uint32_t lastLiveMs = 0;  // net task (tick)

// Server task only (pushLive runs there, from the queue or inside a long request).
uint32_t lastPushMs = 0;
int deadFds[kMaxSockets];  // sockets whose send failed; closing, not to be sent to again
size_t deadCount = 0;

// The live key, and which one it is, counted from 1: what a WebSocket that gave the right key has
// as its session context. Server task only.
std::string liveKeyText;
uintptr_t liveKeyNumber = 0;
uint32_t liveKeyAccess = 0;  // net::accessGeneration() it was made for

// What comes in, but for the content of a request that is handled (receivePiece). Server task only.
dash::ReadPace headPace = dash::kHeadPace;
int headPaceOf = -1;  // the connection it is about
int handling = 0;

struct Handling {
    Handling() {
        ++handling;
        contentBegins();
    }
    ~Handling() {
        if (--handling == 0) headPace.begin();
    }
};

int receiveSome(int fd, char* buf, size_t len, int flags) {
    const int n = recv(fd, buf, len, flags);
    if (n < 0) return errno == EAGAIN || errno == EINTR ? HTTPD_SOCK_ERR_TIMEOUT : HTTPD_SOCK_ERR_FAIL;
    return n;
}

int receive(httpd_handle_t, int fd, char* buf, size_t len, int flags) {
    if (buf == nullptr) return HTTPD_SOCK_ERR_INVALID;
    if (handling > 0) return receiveSome(fd, buf, len, flags);
    if (fd != headPaceOf) headPace.begin();
    headPaceOf = fd;
    if (!headPace.goesOn()) return HTTPD_SOCK_ERR_FAIL;  // the server closes it
    const uint32_t from = millis();
    const int n = receiveSome(fd, buf, len, flags);
    headPace.read(dash::msAge(millis(), from), n > 0 ? uint32_t(n) : 0);
    return n;
}

esp_err_t onOpen(httpd_handle_t hd, int fd) {
    headPace.begin();
    return httpd_sess_set_recv_override(hd, fd, receive);
}

// A route's handler, behind guarded().
struct Route {
    esp_err_t (*fn)(httpd_req_t*);
    std::string uri;
    bool takesContent;
};

const webassets::Asset* findAsset(const std::string& path) {
    for (size_t i = 0; i < webassets::kAssetCount; ++i) {
        if (path == webassets::kAssets[i].path) return &webassets::kAssets[i];
    }
    return nullptr;
}

// The IPv4 address in `a` as a number (192.168.4.1 = 0xC0A80401), 0 when it has none. The server
// listens on IPv6 too, where an IPv4 address looks like ::ffff:192.168.4.1.
uint32_t ipv4Of(const sockaddr_storage& a) {
    if (a.ss_family == AF_INET) return ntohl(reinterpret_cast<const sockaddr_in&>(a).sin_addr.s_addr);
    if (a.ss_family != AF_INET6) return 0;
    const uint8_t* b = reinterpret_cast<const sockaddr_in6&>(a).sin6_addr.s6_addr;
    static const uint8_t mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    if (std::memcmp(b, mapped, sizeof mapped) != 0) return 0;
    return uint32_t(b[12]) << 24 | uint32_t(b[13]) << 16 | uint32_t(b[14]) << 8 | b[15];
}

// True for a phone's connectivity check on the dashboard Wi-Fi, or any other address opened
// there: our DNS answers every name. It gets the captive-portal redirect.
bool forAnotherName(httpd_req_t* req) {
    return onOwnWifi(req) && !dash::isOwnHost(header(req, "Host"), net::status().hostname);
}

esp_err_t redirect(httpd_req_t* req, const char* to, const char* text) {
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", to);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, text, HTTPD_RESP_USE_STRLEN);
}

esp_err_t redirectToPortal(httpd_req_t* req) { return redirect(req, "http://192.168.4.1/", "Redirecting to the dashboard"); }

constexpr char kIndex[] = "/index.html";

// What index.html named before there was a fingerprint in it (up to 0.9.1): a browser can still have that one. The
// imports in the script go on from where it is sent.
bool isOldAddress(const std::string& path) { return path == "/js/app.js" || path == "/css/app.css"; }

// The page's files are asked for under webassets::kFiles, with the fingerprint of the whole page in it (tools/web_page.py),
// so a browser may keep them for good. index.html alone it asks for each time (a cheap 304): after a firmware update that
// names the new files. A page that was open meanwhile gets nothing under its own, older fingerprint, never a file of this one.
esp_err_t handleStatic(httpd_req_t* req) {
    std::string path = req->uri;
    const size_t q = path.find('?');
    if (q != std::string::npos) path.resize(q);
    // Also for the page itself: under another name its requests would be refused.
    if (forAnotherName(req)) return redirectToPortal(req);
    if (isOldAddress(path)) return redirect(req, (webassets::kFiles + path).c_str(), "Moved");
    const bool index = path == "/" || path == kIndex;
    constexpr size_t before = sizeof webassets::kFiles - 1;
    if (index) path = kIndex;
    else if (path.compare(0, before, webassets::kFiles) == 0 && path.substr(before) != kIndex) path.erase(0, before);
    else return sendError(req, "404 Not Found", "Not found.");
    const webassets::Asset* a = findAsset(path);
    if (a == nullptr) return sendError(req, "404 Not Found", "Not found.");
    // Also with "not modified", for a page that was stored with the policy of older firmware.
    const std::string policy = dash::pagePolicy(header(req, "Host"));
    httpd_resp_set_hdr(req, "Content-Security-Policy", policy.c_str());
    httpd_resp_set_hdr(req, "Cache-Control", index ? "no-cache" : "public, max-age=31536000, immutable");
    httpd_resp_set_hdr(req, "ETag", a->etag);
    if (header(req, "If-None-Match") == a->etag) {
        httpd_resp_set_status(req, "304 Not Modified");
        return httpd_resp_send(req, nullptr, 0);
    }
    httpd_resp_set_type(req, a->type);
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    return httpd_resp_send(req, reinterpret_cast<const char*>(a->data), a->size);
}

esp_err_t handleNotFound(httpd_req_t* req, httpd_err_code_t) {
    const Handling now;
    if (forAnotherName(req)) return redirectToPortal(req);
    sendError(req, "404 Not Found", "Not found.");
    return ESP_OK;
}

// The first message of a page: {"t":"key","key":"..."} (liveKey()). Nothing else is done over the
// WebSocket. False closes the connection: the page connects again and asks for the key again.
bool handleWsMessage(httpd_req_t* req, const std::string& text) {
    JsonDocument doc;
    if (deserializeJson(doc, text)) return true;
    if (std::strcmp(doc["t"] | "", "key") != 0) return true;
    if (!dash::sameSecret(doc["key"] | "", liveKey())) return false;
    req->sess_ctx = reinterpret_cast<void*>(liveKeyNumber);
    req->free_ctx = [](void*) {};  // a number, nothing to free
    return true;
}

// Reads at the pace of a head: no Handling here.
esp_err_t handleWs(httpd_req_t* req) {
    // Older ESP-IDF versions call this once with GET after the handshake; 5.5 does not.
    if (req->method == HTTP_GET) return ESP_OK;
    httpd_ws_frame_t pkt = {};
    pkt.type = HTTPD_WS_TYPE_TEXT;
    esp_err_t err = httpd_ws_recv_frame(req, &pkt, 0);
    if (err != ESP_OK) return err;
    if (pkt.len == 0) return ESP_OK;
    if (pkt.len > kMaxWsMessage) return ESP_FAIL;  // closes the connection
    std::string buf(pkt.len, '\0');
    pkt.payload = reinterpret_cast<uint8_t*>(&buf[0]);
    err = httpd_ws_recv_frame(req, &pkt, pkt.len);
    if (err != ESP_OK) return err;
    headPace.begin();
    if (pkt.type == HTTPD_WS_TYPE_TEXT && !handleWsMessage(req, buf)) return ESP_FAIL;
    return ESP_OK;
}

void appendNumber(std::string& s, uint32_t v) {
    char b[12];
    snprintf(b, sizeof b, "%lu", (unsigned long)v);
    s += b;
}

std::string buildLive(uint32_t now) {
    const auto rt = app::runtime();
    std::string s;
    s.reserve(200 + (rt ? rt->profile.catalog.size() * 10 : 0));
    s += "{\"t\":\"live\",\"gen\":";
    appendNumber(s, app::runtimeGeneration());
    s += ",\"pg\":";
    appendNumber(s, rt ? rt->profileGeneration : 0);
    s += ",\"page\":";
    appendNumber(s, rt ? app::shownPage(*rt) : 0);
    if (const int rule = rt ? app::showingRule(*rt) : -1; rule >= 0) {
        s += ",\"rule\":";
        appendNumber(s, uint32_t(rule + 1));
    }
    s += ",\"pages\":";
    appendNumber(s, rt ? uint32_t(rt->screen.pages.size()) : 0);
    s += ",\"up\":";
    appendNumber(s, now / 1000);

    const auto state = app::CanState(app::status.canState.load());
    const bool data = app::framesComeIn(now);
    s += ",\"can\":{\"state\":\"";
    s += app::canStateName(state);
    s += "\",\"kbps\":";
    appendNumber(s, app::status.bitrate.load() / 1000);
    s += ",\"lo\":";
    s += app::status.listenOnly.load() ? "true" : "false";
    if (state == app::CanState::Errors) {
        s += ",\"wait\":";  // seconds that it still listens at least
        appendNumber(s, app::status.canWaitS.load());
        if (app::status.canAlone.load()) s += ",\"alone\":true";
    }
    s += ",\"rx\":";
    appendNumber(s, app::status.framesRx.load());
    s += ",\"data\":";
    s += data ? "true" : "false";
    s += ",\"err\":";  // the last minute (or less just after a CAN start): bus errors, frames, seconds
    appendNumber(s, app::status.minuteErrors.load());
    s += ",\"fpm\":";
    appendNumber(s, app::status.minuteFrames.load());
    s += ",\"win\":";
    appendNumber(s, app::status.minuteMs.load() / 1000);
    s += app::safeMode() ? "},\"safe\":true,\"demo\":" : "},\"demo\":";
    s += app::requests.demo.load() ? "true" : "false";
    const std::string upd = online::availableVersion();
    if (!upd.empty()) {
        s += ",\"upd\":\"";
        s += upd;  // digits, dots and dashes only (parseRelease)
        s += '"';
    }

    s += ",\"v\":[";
    if (rt) {
        const auto& entries = rt->profile.catalog.entries();
        char b[24];
        for (size_t slot = 0; slot < entries.size(); ++slot) {
            if (slot) s += ',';
            const dash::ValueReading r = app::values.read(slot, now, app::kStaleAfterMs);
            if (r.state != dash::ValueState::Fresh || !std::isfinite(r.value)) {
                s += "null";
                continue;
            }
            int decimals = entries[slot].decimals + 1;
            if (decimals > 4) decimals = 4;
            snprintf(b, sizeof b, "%.*f", decimals, double(r.value));
            s += b;
        }
    }
    s += "]}";
    return s;
}

uint32_t livePeriodMs() { return ota::uploading() ? kLiveDuringUpdateMs : kLivePeriodMs; }

bool isDead(int fd) {
    for (size_t i = 0; i < deadCount; ++i) {
        if (deadFds[i] == fd) return true;
    }
    return false;
}

// Closed once the current request is done; until then nothing more is sent to it.
void closeClient(int fd) {
    if (deadCount < kMaxSockets) deadFds[deadCount++] = fd;
    httpd_sess_trigger_close(server, fd);
}

// True for a WebSocket that gave the live key. One that gave an older key is closed, so its page
// asks for the new one; one that gave none yet just gets nothing.
bool mayGetLive(int fd) {
    liveKey();  // a new one, if the access to the page changed
    const uintptr_t given = reinterpret_cast<uintptr_t>(httpd_sess_get_ctx(server, fd));
    if (given != 0 && given != liveKeyNumber) closeClient(fd);
    return given == liveKeyNumber;
}

// Server task only. Sends the live message to every WebSocket client that has room for it.
// ESP-IDF 5.5 does not call the handler after the handshake, so the clients are found here
// each time.
//
// A client on a weak link (the dashboard far from the router) takes the messages more slowly
// than they come. It gets none until it has caught up: a live message is a snapshot, so an
// old one is not worth sending late, and a send into a full socket would stall this task for
// send_wait_timeout and then close the connection, which the page shows as "connection lost".
// lwIP's select() calls a socket writable while more than half its send buffer is free
// (TCP_SNDLOWAT), so a live message always fits at once.
void pushLive(uint32_t now) {
    lastPushMs = now;
    size_t count = kMaxSockets;
    int fds[kMaxSockets];
    if (httpd_get_client_list(server, &count, fds) != ESP_OK) return;
    // Forget the failed sockets that the server has closed by now.
    size_t keep = 0;
    for (size_t d = 0; d < deadCount; ++d) {
        bool open = false;
        for (size_t i = 0; i < count; ++i) open = open || fds[i] == deadFds[d];
        if (open) deadFds[keep++] = deadFds[d];
    }
    deadCount = keep;

    fd_set ready;
    FD_ZERO(&ready);
    int maxFd = -1;
    for (size_t i = 0; i < count; ++i) {
        if (httpd_ws_get_fd_info(server, fds[i]) != HTTPD_WS_CLIENT_WEBSOCKET || isDead(fds[i]) ||
            !mayGetLive(fds[i])) {
            fds[i] = -1;
            continue;
        }
        FD_SET(fds[i], &ready);
        if (fds[i] > maxFd) maxFd = fds[i];
    }
    if (maxFd < 0) return;
    const fd_set all = ready;
    timeval noWait = {0, 0};
    if (select(maxFd + 1, nullptr, &ready, nullptr, &noWait) < 0) ready = all;  // cannot tell: try them all

    std::string msg;  // built for the first client only
    httpd_ws_frame_t f = {};
    f.type = HTTPD_WS_TYPE_TEXT;
    f.final = true;
    for (size_t i = 0; i < count; ++i) {
        if (fds[i] < 0 || !FD_ISSET(fds[i], &ready)) continue;
        if (msg.empty()) {
            msg = buildLive(now);
            f.payload = reinterpret_cast<uint8_t*>(&msg[0]);
            f.len = msg.size();
        }
        if (httpd_ws_send_frame_async(server, fds[i], &f) == ESP_OK) {
            // The page never sends on this socket, so to the server it looks idle: without
            // this, a new connection while all sockets are taken (lru_purge_enable) would
            // close the live connection first.
            httpd_sess_update_lru_counter(server, fds[i]);
        } else {
            closeClient(fds[i]);  // a long upload must not wait for this socket every 100 ms
        }
    }
}

// Queued by tick(): runs in the server task between requests, so it never races with one.
void liveWork(void*) {
    liveQueued.store(false);
    pushLive(millis());
}

// The request was here already. With what came of it (`first`), when that is still known: the browser
// sent it again because that answer got lost.
esp_err_t sendRepeated(httpd_req_t* req, const dash::LastAnswers::Answer* first) {
    if (first != nullptr && !first->whole) return sendNeedsSession(req);
    JsonDocument doc;
    doc["ok"] = false;
    doc["error"] = "The dashboard got this request before, but its answer got lost. Look whether the change is there, "
                   "and try again if it is not.";
    doc["lock"] = "repeat";
    if (first != nullptr) {
        doc["first"]["status"] = std::atoi(first->status.c_str());
        doc["first"]["answer"] = serialized(first->json);
    }
    return sendJson(req, doc, "409 Conflict");
}

// Every request for the API passes here first (see dashcore/request_guard.h). False: refused,
// and the answer has been sent.
bool allowed(httpd_req_t* req, coded::Request& coded, const Route& route) {
    const std::string& uri = route.uri;
    const dash::WifiConfig wifi = net::config();
    dash::ApiRequest r;
    r.ownWifi = onOwnWifi(req);
    r.change = req->method != HTTP_GET;
    r.route = uri;
    r.host = header(req, "Host");
    r.contentType = header(req, "Content-Type");
    if (!r.ownWifi && wifi.page.open) r.code = coded.check(req);
    r.storage = storage::ready();
    switch (dash::checkRequest(r, wifi)) {
        case dash::Verdict::Allow:
            if (!route.takesContent) coded::contentNotTaken();
            if (!coded::contentIsWrong()) return true;
            sendBrokenUpload(req);
            break;
        case dash::Verdict::WrongHost:
            sendError(req, "403 Forbidden",
                      "The dashboard only answers at its own address: open http://192.168.4.1/ or http://" + wifi.hostname +
                          ".local/.");
            break;
        case dash::Verdict::WrongType:
            sendError(req, "415 Unsupported Media Type",
                      "The dashboard only accepts changes sent by its own page (as application/json or "
                      "application/octet-stream).");
            break;
        case dash::Verdict::Closed:
            sendLocked(req, "403 Forbidden", "closed", "This page is closed on this network.");
            break;
        case dash::Verdict::NeedsLogin:
            sendLocked(req, "401 Unauthorized", "login", "Log in first.");
            break;
        case dash::Verdict::NeedsSession:
            sendNeedsSession(req);
            break;
        case dash::Verdict::Repeated:
            sendRepeated(req, coded.firstAnswer());
            break;
        case dash::Verdict::OwnWifiOnly:
            sendError(req, "403 Forbidden",
                      uri == dash::kFirmwareRoute
                          ? "A firmware file can only be installed on the dashboard's own Wi-Fi. Installing from the "
                            "internet works from here."
                          : "This can only be done on the dashboard's own Wi-Fi.");
            break;
        case dash::Verdict::NoStorage:
            sendError(req, "503 Service Unavailable", std::string(storage::kNotOpen) + " Nothing can be saved now.");
            break;
    }
    return false;
}

esp_err_t guarded(httpd_req_t* req) {
    const Handling now;
    const Route* r = static_cast<const Route*>(req->user_ctx);
    if (r->uri.compare(0, 5, "/api/") != 0) return r->fn(req);
    coded::Request coded;
    if (!allowed(req, coded, *r)) return ESP_OK;
    return r->fn(req);
}

void addRoute(httpd_handle_t s, const char* uri, httpd_method_t method, const Route& route) {
    httpd_uri_t u = {};
    u.uri = uri;
    u.method = method;
    u.handler = guarded;
    u.user_ctx = new Route(route);  // lives as long as the server
    const esp_err_t err = httpd_register_uri_handler(s, &u);
    if (err != ESP_OK) app::logf("[web] cannot register %s: %s", uri, esp_err_to_name(err));
}

}  // namespace

void route(httpd_handle_t s, const char* uri, httpd_method_t method, esp_err_t (*fn)(httpd_req_t*)) {
    addRoute(s, uri, method, Route{fn, uri, false});
}

void routeWithContent(httpd_handle_t s, const char* uri, httpd_method_t method, esp_err_t (*fn)(httpd_req_t*)) {
    addRoute(s, uri, method, Route{fn, uri, true});
}

esp_err_t sendLocked(httpd_req_t* req, const char* status, const char* lock, const char* message) {
    JsonDocument doc;
    doc["ok"] = false;
    doc["error"] = message;
    doc["lock"] = lock;
    if (std::strcmp(lock, "closed") != 0) doc["challenge"] = coded::newChallenge();
    return sendJson(req, doc, status);
}

esp_err_t sendNeedsSession(httpd_req_t* req) {
    return sendLocked(req, "401 Unauthorized", "session",
                      "The dashboard did not accept this request, and nothing was changed. Reload this page and try again.");
}

const std::string& liveKey() {
    const uint32_t access = net::accessGeneration();
    if (liveKeyNumber == 0 || access != liveKeyAccess) {
        liveKeyText = net::randomHex(16);
        liveKeyAccess = access;
        ++liveKeyNumber;
    }
    return liveKeyText;
}

bool onOwnWifi(httpd_req_t* req) {
    const int fd = httpd_req_to_sockfd(req);
    sockaddr_storage local = {}, peer = {};
    socklen_t localLen = sizeof local, peerLen = sizeof peer;
    if (getsockname(fd, reinterpret_cast<sockaddr*>(&local), &localLen) != 0 ||
        getpeername(fd, reinterpret_cast<sockaddr*>(&peer), &peerLen) != 0) {
        return false;
    }
    return dash::onOwnWifi(ipv4Of(local), ipv4Of(peer));
}

void liveDuringRequest() {
    if (server == nullptr) return;
    const uint32_t now = millis();
    if (dash::msElapsed(now, lastPushMs, livePeriodMs())) pushLive(now);
}

dash::Viewport screenViewport() {
    const DisplayConfig d = app::getConfig().display;
    const bool swap = d.rotation & 1;
    return dash::Viewport(int16_t(swap ? d.height : d.width), int16_t(swap ? d.width : d.height), d.round);
}

bool start() {
    if (server != nullptr) return true;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 10240;
    cfg.core_id = 0;
    cfg.task_priority = tskIDLE_PRIORITY + 5;
    cfg.max_open_sockets = kMaxSockets;
    cfg.max_uri_handlers = 80;
    cfg.max_resp_headers = 8;
    cfg.lru_purge_enable = true;  // phones open many connections (captive checks)
    cfg.send_wait_timeout = 3;    // a sleeping phone must not stall the server for long
    cfg.recv_wait_timeout = 5;
    cfg.open_fn = onOpen;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    // The default is 1024. Chromium sends up to 612 bytes of its own, and on another network than the own
    // Wi-Fi the code of a request (dash::kCodeHeader) adds 172. Memory is only taken for what comes in.
    cfg.max_req_hdr_len = 2048;
    const esp_err_t err = httpd_start(&server, &cfg);
    if (err != ESP_OK) {
        app::logf("[web] server did not start: %s", esp_err_to_name(err));
        server = nullptr;
        return false;
    }

    httpd_uri_t ws = {};
    ws.uri = "/ws";
    ws.method = HTTP_GET;
    ws.handler = handleWs;
    ws.is_websocket = true;
    httpd_register_uri_handler(server, &ws);

    registerScreenApi(server);
    registerSystemApi(server);
    registerCanApi(server);
    registerProfilesApi(server);
    registerBackgroundApi(server);
    registerMapsApi(server);
    registerLogsApi(server);
    routeWithContent(server, dash::kFirmwareRoute, HTTP_POST, ota::handleUpload);
    routeWithContent(server, "/api/update/previous", HTTP_POST, ota::handlePrevious);
    route(server, "/*", HTTP_GET, handleStatic);  // last: everything else
    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, handleNotFound);

    started.store(millis() | 1u);
    app::logf("[web] server running: http://%s/ and http://%s.local/", net::status().apIp.c_str(),
              net::status().hostname.c_str());
    return true;
}

bool running() { return server != nullptr; }
const char* pageBuild() { return webassets::kBuild; }
uint32_t startedMs() { return started.load(); }

void tick(uint32_t nowMs) {
    if (server == nullptr) return;
    if (!dash::msElapsed(nowMs, lastLiveMs, livePeriodMs()) || liveQueued.load()) return;
    lastLiveMs = nowMs;
    // The server task finds the clients and builds the message (only when there is one).
    // While it is busy with a long upload, that request sends them (liveDuringRequest).
    liveQueued.store(true);
    if (httpd_queue_work(server, liveWork, nullptr) != ESP_OK) liveQueued.store(false);
}

}  // namespace web
