#pragma once

#include <ArduinoJson.h>
#include <esp_http_server.h>

#include <string>

// Small helpers around esp_http_server for the JSON API.
namespace web {

esp_err_t sendJson(httpd_req_t* req, const JsonDocument& doc, const char* status = "200 OK");
esp_err_t sendError(httpd_req_t* req, const char* status, const std::string& message);
esp_err_t sendOk(httpd_req_t* req);

// Reads the whole request body (at most maxLen bytes). On failure an error response has
// been sent and the caller returns ESP_OK.
bool readBody(httpd_req_t* req, std::string& out, size_t maxLen);

// Reads the body as a JSON object. On failure an error response has been sent.
bool readJson(httpd_req_t* req, JsonDocument& doc, size_t maxLen = 4096);

bool queryValue(httpd_req_t* req, const char* key, std::string& out);
std::string header(httpd_req_t* req, const char* name);

}  // namespace web
