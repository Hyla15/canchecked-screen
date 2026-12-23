#include "http.h"

#include <LittleFS.h>

#include <memory>
#include <string>

#include "app/logs.h"
#include "coded_request.h"
#include "dashcore/ms_time.h"
#include "dashcore/request_guard.h"
#include "dashcore/upload_room.h"
#include "server.h"
#include "storage/fs_util.h"

namespace web {
namespace {

constexpr size_t kSendChunk = 4096;

dash::ReadPace contentPace = dash::kContentPace;

}  // namespace

esp_err_t sendJson(httpd_req_t* req, const JsonDocument& doc, const char* status) {
    std::string body;
    serializeJson(doc, body);
    return sendJsonText(req, body, status);
}

esp_err_t sendJsonText(httpd_req_t* req, const std::string& body, const char* status) {
    coded::answered(status, body);
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, body.data(), body.size());
}

esp_err_t sendError(httpd_req_t* req, const char* status, const std::string& message) {
    JsonDocument doc;
    doc["ok"] = false;
    doc["error"] = message;
    return sendJson(req, doc, status);
}

esp_err_t sendOk(httpd_req_t* req) {
    JsonDocument doc;
    doc["ok"] = true;
    return sendJson(req, doc);
}

bool readBody(httpd_req_t* req, std::string& out, size_t maxLen) {
    const size_t len = req->content_len;
    if (len > maxLen) {
        sendError(req, "413 Payload Too Large", "The request is too large.");
        return false;
    }
    out.assign(len, '\0');
    return receiveAll(req, reinterpret_cast<uint8_t*>(&out[0]), len);
}

bool readJson(httpd_req_t* req, JsonDocument& doc, size_t maxLen) {
    std::string body;
    if (!readBody(req, body, maxLen)) return false;
    if (deserializeJson(doc, body) || !doc.is<JsonObject>()) {
        sendError(req, "400 Bad Request", "The request is not a JSON object.");
        return false;
    }
    return true;
}

void addTexts(JsonArray out, const std::vector<std::string>& texts) {
    for (const std::string& text : texts) out.add(text);
}

bool queryValue(httpd_req_t* req, const char* key, std::string& out) {
    const size_t len = httpd_req_get_url_query_len(req);
    if (len == 0) return false;
    std::string query(len + 1, '\0');
    if (httpd_req_get_url_query_str(req, &query[0], query.size()) != ESP_OK) return false;
    char value[64];
    if (httpd_query_key_value(query.c_str(), key, value, sizeof value) != ESP_OK) return false;
    out = value;
    return true;
}

std::string header(httpd_req_t* req, const char* name) {
    const size_t len = httpd_req_get_hdr_value_len(req, name);
    if (len == 0) return "";
    std::string v(len + 1, '\0');
    if (httpd_req_get_hdr_value_str(req, name, &v[0], v.size()) != ESP_OK) return "";
    v.resize(len);
    return v;
}

std::string uriTail(httpd_req_t* req, const char* prefix) {
    const size_t skip = strlen(prefix);
    std::string rest = strncmp(req->uri, prefix, skip) == 0 ? std::string(req->uri + skip) : std::string();
    const size_t query = rest.find('?');
    if (query != std::string::npos) rest.resize(query);
    return rest;
}

esp_err_t sendFile(httpd_req_t* req, const char* path, const char* type, const std::string& missing) {
    storage::OpenFile f;
    if (!f.open(path)) return sendError(req, "404 Not Found", missing);
    return sendFilePart(req, f.file(), 0, f.file().size(), type);
}

esp_err_t sendFilePart(httpd_req_t* req, fs::File& f, size_t from, size_t to, const char* type,
                       const std::vector<uint8_t>& before) {
    std::unique_ptr<char[]> buf(new (std::nothrow) char[kSendChunk]);
    if (!buf) return sendError(req, "503 Service Unavailable", "Not enough memory right now. Try again in a moment.");
    if (to < from || to > f.size() || !f.seek(from)) return sendError(req, "500 Internal Server Error", "The file is broken.");
    httpd_resp_set_type(req, type);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    if (!before.empty() &&
        httpd_resp_send_chunk(req, reinterpret_cast<const char*>(before.data()), ssize_t(before.size())) != ESP_OK) {
        return ESP_FAIL;
    }
    for (size_t left = to - from; left > 0;) {
        const size_t n = f.read(reinterpret_cast<uint8_t*>(buf.get()), left < kSendChunk ? left : kSendChunk);
        if (n == 0) return ESP_FAIL;  // the chunks so far went out: nothing else to tell
        if (httpd_resp_send_chunk(req, buf.get(), n) != ESP_OK) return ESP_FAIL;
        left -= n;
        liveDuringRequest();
    }
    return httpd_resp_send_chunk(req, nullptr, 0);
}

esp_err_t sendBytes(httpd_req_t* req, const uint8_t* data, size_t size) {
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, reinterpret_cast<const char*>(data), ssize_t(size));
}

void contentBegins() { contentPace.begin(); }

int receivePiece(httpd_req_t* req, void* buf, size_t len) {
    for (;;) {
        if (!contentPace.goesOn()) {
            coded::contentBrokeOff();
            return 0;
        }
        const uint32_t from = millis();
        const int n = httpd_req_recv(req, static_cast<char*>(buf), len);
        contentPace.read(dash::msAge(millis(), from), n > 0 ? uint32_t(n) : 0);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;  // after 5 s (recv_wait_timeout)
        if (n <= 0) {
            coded::contentBrokeOff();
            return -1;
        }
        liveDuringRequest();
        return coded::contentPiece(buf, size_t(n)) ? n : 0;
    }
}

esp_err_t sendBrokenUpload(httpd_req_t* req, const std::vector<uint32_t>& gone) {
    if (coded::contentWasChanged()) {
        return sendError(req, "400 Bad Request", dash::brokenUploadText("What arrived is not what was sent.", gone));
    }
    return sendError(req, "408 Request Timeout", dash::brokenUploadText("The upload broke off.", gone));
}

bool receiveAll(httpd_req_t* req, uint8_t* buf, size_t len) {
    for (size_t got = 0; got < len;) {
        const int n = receivePiece(req, buf + got, len - got);
        if (n <= 0) {
            sendBrokenUpload(req);
            return false;
        }
        got += size_t(n);
    }
    return true;
}

bool checkUpload(httpd_req_t* req, size_t maxBytes, const char* tooLarge) {
    const size_t len = req->content_len;
    if (len == 0) {
        sendError(req, "400 Bad Request", "The file is empty.");
        return false;
    }
    if (len > maxBytes) {
        sendError(req, "413 Payload Too Large", tooLarge);
        return false;
    }
    if (!logs::canMakeRoom(len + storage::kSpareBytes)) {
        sendError(req, "507 Insufficient Storage", storage::noRoomMessage());
        return false;
    }
    return true;
}

}  // namespace web
