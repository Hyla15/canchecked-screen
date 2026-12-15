#include "server.h"

#include <Arduino.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <lwip/sockets.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <string>

#include "app/app_state.h"
#include "app/runtime.h"
#include "app/safe_mode.h"
#include "dashcore/ms_time.h"
#include "dashcore/nav.h"
#include "dashcore/request_guard.h"
#include "generated/web_assets.h"
#include "http.h"
#include "input/nav_input.h"
#include "net/wifi_manager.h"
#include "ota/online_update.h"
#include "ota/ota.h"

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

// A route's handler, behind guarded().
struct Route {
    esp_err_t (*fn)(httpd_req_t*);
};

const webassets::Asset* findAsset(const std::string& path) {
    for (size_t i = 0; i < webassets::kAssetCount; ++i) {
        if (path == webassets::kAssets[i].path) return &webassets::kAssets[i];
    }
    return nullptr;
}

// True if the request was meant for the dashboard (by IP or name), false for a phone's
// connectivity check to some other host, which gets the captive-portal redirect.
bool forUs(httpd_req_t* req) {
    std::string host = header(req, "Host");
    const size_t colon = host.find(':');
    if (colon != std::string::npos) host.resize(colon);
    if (host.empty()) return true;
    for (char& c : host) c = char(tolower(static_cast<unsigned char>(c)));
    const net::Status st = net::status();
    return host == st.apIp || host == st.hostname + ".local" || host == st.hostname ||
           (!st.staIp.empty() && host == st.staIp);
}

esp_err_t redirectToPortal(httpd_req_t* req) {
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, "Redirecting to the dashboard", HTTPD_RESP_USE_STRLEN);
}

esp_err_t handleStatic(httpd_req_t* req) {
    std::string path = req->uri;
    const size_t q = path.find('?');
    if (q != std::string::npos) path.resize(q);
    if (path == "/") path = "/index.html";
    const webassets::Asset* a = findAsset(path);
    if (a == nullptr) {
        if (!forUs(req)) return redirectToPortal(req);
        return sendError(req, "404 Not Found", "Not found.");
    }
    if (header(req, "If-None-Match") == a->etag) {
        httpd_resp_set_status(req, "304 Not Modified");
        httpd_resp_set_hdr(req, "ETag", a->etag);
        return httpd_resp_send(req, nullptr, 0);
    }
    httpd_resp_set_type(req, a->type);
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    // Revalidate every time (cheap 304): after a firmware update the new files show at once.
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    httpd_resp_set_hdr(req, "ETag", a->etag);
    return httpd_resp_send(req, reinterpret_cast<const char*>(a->data), a->size);
}

esp_err_t handleNotFound(httpd_req_t* req, httpd_err_code_t) {
    if (!forUs(req)) return redirectToPortal(req);
    sendError(req, "404 Not Found", "Not found.");
    return ESP_OK;
}

void handleWsMessage(const std::string& text) {
    JsonDocument doc;
    if (deserializeJson(doc, text)) return;
    const char* type = doc["t"] | "";
    if (std::strcmp(type, "nav") == 0) {
        dash::NavAction a;
        if (dash::navActionFromName(doc["a"] | "", a)) input::post(a);
    }
}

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
    if (pkt.type == HTTPD_WS_TYPE_TEXT) handleWsMessage(buf);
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
    appendNumber(s, rt ? rt->screen.activePage : 0);
    s += ",\"pages\":";
    appendNumber(s, rt ? uint32_t(rt->screen.pages.size()) : 0);
    s += ",\"up\":";
    appendNumber(s, now / 1000);

    const auto state = app::CanState(app::status.canState.load());
    const bool data = app::status.anyFrame.load() &&
                      dash::msSince(now, app::status.lastFrameMs.load()) <= int32_t(app::kStaleAfterMs);
    s += ",\"can\":{\"state\":\"";
    s += app::canStateName(state);
    s += "\",\"kbps\":";
    appendNumber(s, app::status.bitrate.load() / 1000);
    s += ",\"lo\":";
    s += app::status.listenOnly.load() ? "true" : "false";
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
        if (httpd_ws_get_fd_info(server, fds[i]) != HTTPD_WS_CLIENT_WEBSOCKET || isDead(fds[i])) {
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
            // Closed once the current request is done; until then a long upload must not
            // wait for this socket again every 100 ms.
            if (deadCount < kMaxSockets) deadFds[deadCount++] = fds[i];
            httpd_sess_trigger_close(server, fds[i]);
        }
    }
}

// Queued by tick(): runs in the server task between requests, so it never races with one.
void liveWork(void*) {
    liveQueued.store(false);
    pushLive(millis());
}

// Every request that changes something passes here first (see dashcore/request_guard.h).
bool allowChange(httpd_req_t* req) {
    const std::string hostname = net::status().hostname;
    if (!dash::isOwnHost(header(req, "Host"), hostname)) {
        sendError(req, "403 Forbidden",
                  "Changes are only accepted on the dashboard's own address: open http://192.168.4.1/ or http://" +
                      hostname + ".local/.");
        return false;
    }
    if (!dash::isApiContentType(header(req, "Content-Type"))) {
        sendError(req, "415 Unsupported Media Type",
                  "The dashboard only accepts changes sent by its own page (as application/json or "
                  "application/octet-stream).");
        return false;
    }
    return true;
}

esp_err_t guarded(httpd_req_t* req) {
    const Route* r = static_cast<const Route*>(req->user_ctx);
    if (req->method != HTTP_GET && !allowChange(req)) return ESP_OK;
    return r->fn(req);
}

}  // namespace

void route(httpd_handle_t s, const char* uri, httpd_method_t method, esp_err_t (*fn)(httpd_req_t*)) {
    httpd_uri_t u = {};
    u.uri = uri;
    u.method = method;
    u.handler = guarded;
    u.user_ctx = new Route{fn};  // lives as long as the server
    const esp_err_t err = httpd_register_uri_handler(s, &u);
    if (err != ESP_OK) app::logf("[web] cannot register %s: %s", uri, esp_err_to_name(err));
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
    cfg.max_uri_handlers = 48;
    cfg.max_resp_headers = 8;
    cfg.lru_purge_enable = true;  // phones open many connections (captive checks)
    cfg.send_wait_timeout = 3;    // a sleeping phone must not stall the server for long
    cfg.recv_wait_timeout = 5;
    cfg.uri_match_fn = httpd_uri_match_wildcard;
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
    route(server, "/api/update", HTTP_POST, ota::handleUpload);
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
