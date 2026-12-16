// CAN API for the sniffer page: the last frame of every CAN ID with its rate and count.
// The page decodes the signals itself with signals.json (web/js/dbc/decode.js), so the
// dashboard only hands out raw bytes.

#include <Arduino.h>

#include <memory>

#include "app/app_state.h"
#include "dashcore/ms_time.h"
#include "http.h"
#include "server.h"

namespace web {
namespace {

constexpr size_t kMaxFrames = 128;  // as app::frameStats
constexpr TickType_t kStatsWait = pdMS_TO_TICKS(50);

esp_err_t sendBusy(httpd_req_t* req) {
    return sendError(req, "503 Service Unavailable", "The CAN task is busy, try again.");
}

void hexBytes(const uint8_t* data, uint8_t len, char* out) {
    static const char kHex[] = "0123456789ABCDEF";
    for (uint8_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[data[i] >> 4];
        out[i * 2 + 1] = kHex[data[i] & 0xF];
    }
    out[len * 2] = '\0';
}

// GET /api/frames
// {"now":123456,"ids":12,"untracked":0,"rx":4567,"frames":[
//   {"id":768,"ext":false,"dlc":8,"data":"D007000000000000","hz":50.0,"n":1234,"age":12}]}
esp_err_t getFrames(httpd_req_t* req) {
    std::unique_ptr<dash::FrameStatsEntry[]> entries(new (std::nothrow) dash::FrameStatsEntry[kMaxFrames]);
    if (!entries) return sendError(req, "503 Service Unavailable", "Not enough memory right now.");
    size_t count = 0;
    size_t ids = 0;
    uint32_t untracked = 0;
    {
        const app::Lock lock(app::statsMutex, kStatsWait);
        if (!lock) return sendBusy(req);
        count = app::frameStats.snapshot(entries.get(), kMaxFrames);
        ids = app::frameStats.size();
        untracked = app::frameStats.untracked();
    }

    const uint32_t now = millis();
    JsonDocument doc;
    doc["now"] = now;
    doc["ids"] = ids;
    doc["untracked"] = untracked;
    doc["rx"] = app::status.framesRx.load();
    JsonArray frames = doc["frames"].to<JsonArray>();
    char hex[17];
    for (size_t i = 0; i < count; ++i) {
        const dash::FrameStatsEntry& e = entries[i];
        JsonObject o = frames.add<JsonObject>();
        o["id"] = e.id;
        o["ext"] = e.extended;
        o["dlc"] = e.dlc;
        hexBytes(e.data, e.dlc > 8 ? 8 : e.dlc, hex);
        o["data"] = hex;
        o["hz"] = serialized(String(e.rateHz, 1));
        o["n"] = e.total;
        o["age"] = dash::msAge(now, e.lastMs);
    }
    return sendJson(req, doc);
}

// POST /api/frames/reset: clears the counters (the IDs reappear with their next frame).
esp_err_t postFramesReset(httpd_req_t* req) {
    {
        const app::Lock lock(app::statsMutex, kStatsWait);
        if (!lock) return sendBusy(req);
        app::frameStats.reset();
    }
    return sendOk(req);
}

}  // namespace

void registerCanApi(httpd_handle_t s) {
    route(s, "/api/frames", HTTP_GET, getFrames);
    route(s, "/api/frames/reset", HTTP_POST, postFramesReset);
}

}  // namespace web
