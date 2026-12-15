#include "json_doc.h"

namespace dash {

bool parseJsonObject(JsonDocument& doc, const char* json, size_t len, const char* what, std::string& err) {
    const DeserializationError e = deserializeJson(doc, json, len);
    if (e) {
        err = std::string(what) + ": " + e.c_str();
        return false;
    }
    if (!doc.is<JsonObject>()) {
        err = std::string(what) + ": not a JSON object";
        return false;
    }
    return true;
}

bool parseJsonFile(JsonDocument& doc, const char* json, size_t len, const char* what, int schema,
                   std::string& err) {
    if (!parseJsonObject(doc, json, len, what, err)) return false;
    const int written = doc["schema"] | schema;
    if (written > schema) {
        err = std::string(what) + " was written by newer firmware (schema " + std::to_string(written) + ")";
        return false;
    }
    return true;
}

}  // namespace dash
