#include "profile_index.h"

#include <ArduinoJson.h>

#include <algorithm>

#include "profile.h"

namespace dash {

bool parseProfileIndex(const std::string& text, ProfileIndex& out, int& schema, std::string& err) {
    out = ProfileIndex{};
    JsonDocument doc;
    if (const DeserializationError e = deserializeJson(doc, text)) {
        err = std::string("The profile list cannot be read (index.json: ") + e.c_str() + ").";
        return false;
    }
    schema = doc["schema"] | kProfileIndexSchema;
    out.active = doc["active"] | "";
    for (JsonObjectConst o : doc["profiles"].as<JsonArrayConst>()) {
        ProfileIndexEntry entry;
        entry.id = o["id"] | "";
        entry.name = o["name"] | "";
        if (isValidProfileId(entry.id)) out.profiles.push_back(entry);
    }
    if (out.profiles.empty() && schema <= kProfileIndexSchema) {
        err = "The profile list cannot be read (index.json: no profiles).";
        return false;
    }
    return true;
}

std::string serializeProfileIndex(const ProfileIndex& index) {
    JsonDocument doc;
    doc["schema"] = kProfileIndexSchema;
    doc["active"] = index.active;
    JsonArray list = doc["profiles"].to<JsonArray>();
    for (const ProfileIndexEntry& e : index.profiles) {
        JsonObject o = list.add<JsonObject>();
        o["id"] = e.id;
        o["name"] = e.name;
    }
    std::string out;
    serializeJsonPretty(doc, out);
    out.push_back('\n');
    return out;
}

std::string activeBeforeDamage(const std::string& damaged, const std::vector<ProfileIndexEntry>& there,
                               const std::string& standard) {
    const auto has = [&](const std::string& id) {
        return std::any_of(there.begin(), there.end(), [&](const ProfileIndexEntry& e) { return e.id == id; });
    };
    const std::string key = "\"active\"";
    const size_t at = damaged.find(key);
    const size_t from = at == std::string::npos ? at : damaged.find_first_not_of(" \t\r\n:", at + key.size());
    if (from != std::string::npos && damaged[from] == '"') {
        const std::string id = damaged.substr(from + 1, damaged.find('"', from + 1) - from - 1);
        if (has(id)) return id;
    }
    return has(standard) || there.empty() ? standard : there.front().id;
}

}  // namespace dash
