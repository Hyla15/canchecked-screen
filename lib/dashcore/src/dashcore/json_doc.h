#pragma once

#include <ArduinoJson.h>

#include <string>

namespace dash {

// Parses the text of one of the dashboard's JSON files; `what` is its name, for the message
// (display.json, wifi.json, the files of a profile). False with `err` when it is no JSON
// object.
bool parseJsonObject(JsonDocument& doc, const char* json, size_t len, const char* what, std::string& err);

// The same for a file with a "schema" (missing: this firmware's): one that newer firmware
// wrote, with a higher number than `schema`, is refused.
bool parseJsonFile(JsonDocument& doc, const char* json, size_t len, const char* what, int schema,
                   std::string& err);

}  // namespace dash
