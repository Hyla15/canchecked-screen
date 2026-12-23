// Log API: the logs that the dashboard keeps (app/logs.h). What is logged is in display.json ("log"), and so in
// /api/screen.
//
//   GET    /api/logs             the logs, whether it records, and how much room there is
//   GET    /api/logs/<id>        one of them as a file (docs/profile-schema.md, "Log file")
//   DELETE /api/logs/<id>        removes one
//   POST   /api/logs/<id>/save   keeps an automatic one
//   POST   /api/logs/start, /api/logs/stop   recording
//   POST   /api/logs/mark        a mark, now

#include <Arduino.h>

#include <cstdlib>
#include <string>

#include "app/logs.h"
#include "http.h"
#include "server.h"

namespace web {
namespace {

constexpr const char* kPath = "/api/logs/";
constexpr const char* kNone = "There is no such log. It may have made way for a newer one.";

// The number of a log, all of `text`; 0: that is none.
uint32_t numberOf(const std::string& text) {
    if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string::npos) return 0;
    return uint32_t(std::strtoul(text.c_str(), nullptr, 10));
}

const char* kindName(dash::LogEntry::Kind k) {
    return k == dash::LogEntry::Kind::Automatic ? "automatic" : (k == dash::LogEntry::Kind::Recorded ? "recorded" : "saved");
}

esp_err_t getLogs(httpd_req_t* req) {
    const logs::Status s = logs::status();
    JsonDocument doc;
    doc["ready"] = s.ready;
    doc["off"] = s.off;
    doc["running"] = s.running;
    doc["recording"] = s.recording;
    doc["full"] = s.full;
    doc["now"] = millis();
    doc["kept"] = s.kept;
    doc["most"] = s.most;
    doc["all"] = s.all;
    if (s.next != 0) doc["next"] = s.next;
    if (s.lostMs != 0) doc["lostMs"] = s.lostMs;
    doc["mostLogs"] = dash::LogIndex::kMostKept;
    if (s.drive != 0) doc["drive"] = s.drive;
    JsonArray removed = doc["removed"].to<JsonArray>();
    for (const uint32_t id : s.removed) removed.add(id);
    JsonArray out = doc["logs"].to<JsonArray>();
    for (const logs::Item& i : s.items) {
        JsonObject o = out.add<JsonObject>();
        o["id"] = i.log.id;
        o["kind"] = kindName(i.log.kind);
        o["drive"] = i.log.drive;
        o["from"] = i.log.fromMs;
        o["to"] = i.log.toMs;
        o["bytes"] = i.bytes;
        if (i.running) o["running"] = true;
        if (i.recording) o["recording"] = true;
    }
    return sendJson(req, doc);
}

esp_err_t getLog(httpd_req_t* req) {
    const uint32_t id = numberOf(uriTail(req, kPath));
    bool begun = false, broke = false;
    const bool there = id != 0 && logs::read(id, [&](const uint8_t* data, size_t size) {
        if (!begun) {
            httpd_resp_set_type(req, "application/octet-stream");
            httpd_resp_set_hdr(req, "Cache-Control", "no-store");
            begun = true;
        }
        constexpr size_t kPiece = 8192;
        for (size_t at = 0; at < size && !broke; at += kPiece) {
            broke = httpd_resp_send_chunk(req, reinterpret_cast<const char*>(data + at), ssize_t(std::min(kPiece, size - at))) != ESP_OK;
            liveDuringRequest();
        }
        return !broke;
    });
    if (!there) return sendError(req, "404 Not Found", kNone);
    return broke ? ESP_FAIL : httpd_resp_send_chunk(req, nullptr, 0);
}

esp_err_t deleteLog(httpd_req_t* req) {
    const uint32_t id = numberOf(uriTail(req, kPath));
    if (id == 0 || !logs::remove(id)) return sendError(req, "404 Not Found", kNone);
    return sendOk(req);
}

esp_err_t postLog(httpd_req_t* req) {
    const std::string what = uriTail(req, kPath);
    if (what == "start" || what == "stop") {
        logs::record(what == "start");
        if (what == "start" && !logs::recording()) return sendError(req, "503 Service Unavailable", "Logs do not work now: the storage does not open, or the dashboard is in safe mode.");
        return sendOk(req);
    }
    if (what == "mark") {
        if (!logs::running()) return sendError(req, "409 Conflict", "Nothing is logged now, so there is nothing to mark.");
        logs::mark(dash::LogMark::Kind::Hand, "", millis());
        return sendOk(req);
    }
    constexpr const char* kSave = "/save";
    const size_t slash = what.find('/');
    if (slash == std::string::npos || what.compare(slash, std::string::npos, kSave) != 0) return sendError(req, "404 Not Found", "There is no such address.");
    const uint32_t id = numberOf(what.substr(0, slash));
    if (id == 0 || !logs::save(id)) return sendError(req, "404 Not Found", kNone);
    return sendOk(req);
}

}  // namespace

void registerLogsApi(httpd_handle_t s) {
    route(s, "/api/logs", HTTP_GET, getLogs);
    route(s, "/api/logs/*", HTTP_GET, getLog);
    route(s, "/api/logs/*", HTTP_DELETE, deleteLog);
    route(s, "/api/logs/*", HTTP_POST, postLog);
}

}  // namespace web
