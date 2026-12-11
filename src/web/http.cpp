#include "http.h"

#include "server.h"

namespace web {

esp_err_t sendJson(httpd_req_t* req, const JsonDocument& doc, const char* status) {
    std::string body;
    serializeJson(doc, body);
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
    size_t got = 0;
    int timeouts = 0;
    while (got < len) {
        const int n = httpd_req_recv(req, &out[got], len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) continue;
        if (n <= 0) {
            sendError(req, "408 Request Timeout", "The request did not arrive completely.");
            return false;
        }
        got += size_t(n);
        liveDuringRequest();
    }
    return true;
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

}  // namespace web
