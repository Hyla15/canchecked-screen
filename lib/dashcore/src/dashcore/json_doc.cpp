#include "json_doc.h"

#include <utility>

#include "text_util.h"

namespace dash {
namespace {

// More than any object in the dashboard's files has.
constexpr size_t kMostMembers = 300;

// Whether an object in this text has more members than that. ArduinoJson compares the name of each one that comes in with
// all it has, so the time goes with the square of their number: 30,000 took 4 s on a PC.
bool tooManyMembers(const char* json, size_t len) {
    constexpr size_t kDeep = 16;  // deeper than ArduinoJson goes: it refuses those itself
    size_t members[kDeep] = {};
    size_t depth = 0;
    char quote = 0;  // of the string this is in
    for (size_t i = 0; i < len; ++i) {
        const char c = json[i];
        if (quote != 0) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '{' || c == '[') {
            if (++depth >= kDeep) return false;
            members[depth] = 0;
        } else if (c == '}' || c == ']') {
            if (depth > 0) --depth;
        } else if (c == ':' && ++members[depth] > kMostMembers) {
            return true;
        }
    }
    return false;
}

}  // namespace

bool parseJsonObject(JsonDocument& doc, const char* json, size_t len, const char* what, std::string& err) {
    if (tooManyMembers(json, len)) {
        err = std::string(what) + ": an object in it has more than " + std::to_string(kMostMembers) + " members";
        return false;
    }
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

void addWarning(std::vector<std::string>& warnings, std::string text) {
    constexpr size_t kMostText = 300;
    if (warnings.size() > kMaxWarnings) return;
    if (warnings.size() == kMaxWarnings) text = "There is more wrong than these.";
    cutUtf8(text, kMostText);
    warnings.push_back(std::move(text));
}

}  // namespace dash
