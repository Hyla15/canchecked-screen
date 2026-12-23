#pragma once

#include <ArduinoJson.h>
#include <FS.h>
#include <esp_http_server.h>

#include <string>
#include <vector>

// Small helpers around esp_http_server for the JSON API.
namespace web {

esp_err_t sendJson(httpd_req_t* req, const JsonDocument& doc, const char* status = "200 OK");
// The same with JSON that is a text already.
esp_err_t sendJsonText(httpd_req_t* req, const std::string& body, const char* status = "200 OK");
esp_err_t sendError(httpd_req_t* req, const char* status, const std::string& message);
esp_err_t sendOk(httpd_req_t* req);

// Reads the whole request body (at most maxLen bytes). On failure an error response has
// been sent and the caller returns ESP_OK.
bool readBody(httpd_req_t* req, std::string& out, size_t maxLen);

// Reads the body as a JSON object. On failure an error response has been sent.
bool readJson(httpd_req_t* req, JsonDocument& doc, size_t maxLen = 4096);

// Adds each text to a list of the answer (warnings, names).
void addTexts(JsonArray out, const std::vector<std::string>& texts);

bool queryValue(httpd_req_t* req, const char* key, std::string& out);
std::string header(httpd_req_t* req, const char* name);

// What follows `prefix` in the request's URI, without the query ("/api/startup/cat?x" with
// "/api/startup/" -> "cat").
std::string uriTail(httpd_req_t* req, const char* prefix);

// Sends a file of LittleFS as it is, in pieces. Without the file: 404 with `missing`.
esp_err_t sendFile(httpd_req_t* req, const char* path, const char* type, const std::string& missing);
// Sends `before`, then bytes [from, to) of `f`, in pieces.
esp_err_t sendFilePart(httpd_req_t* req, fs::File& f, size_t from, size_t to, const char* type,
                       const std::vector<uint8_t>& before = {});
// Sends bytes built into the firmware (an animal's sprites, a startup animation).
esp_err_t sendBytes(httpd_req_t* req, const uint8_t* data, size_t size);

// Another request is handled: the waiting for its content starts from nothing.
void contentBegins();
// The next piece of the request body, at most `len` bytes into `buf`, waiting out a stalled
// client for half a minute (dash::kContentPace) and keeping the Live tab going meanwhile. The number of bytes; 0
// when the client stopped sending, -1 when the connection is gone. Also 0 in the place of the last
// piece when the whole body is not what the request's code says (coded_request.h): so whoever has
// read all of it has the right one.
int receivePiece(httpd_req_t* req, void* buf, size_t len);
// The answer when receivePiece() ends before the whole body is there. `gone`: the logs that made way for what did come.
esp_err_t sendBrokenUpload(httpd_req_t* req, const std::vector<uint32_t>& gone = {});
// The whole body (req->content_len bytes) into `buf`. On failure an error response has been
// sent and the caller returns ESP_OK.
bool receiveAll(httpd_req_t* req, uint8_t* buf, size_t len);

// Before an upload of req->content_len bytes is stored on LittleFS: not empty, at most
// `maxBytes` (else 413 with `tooLarge`), and room for it beside the settings and the file it
// replaces (which stays until the new one is complete), or room that the logs can make. It only looks:
// whoever stores the file calls logs::makeRoom right before that. On failure an error response has
// been sent.
bool checkUpload(httpd_req_t* req, size_t maxBytes, const char* tooLarge);

}  // namespace web
