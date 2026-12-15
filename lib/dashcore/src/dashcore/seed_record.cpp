#include "seed_record.h"

#include <ArduinoJson.h>

#include <algorithm>

#include "profile.h"

namespace dash {
namespace {

bool contains(const std::vector<std::string>& list, const std::string& s) {
    return std::find(list.begin(), list.end(), s) != list.end();
}

}  // namespace

std::vector<SeedStep> planSeeds(const std::vector<std::string>& seeds, const std::vector<std::string>& listed,
                                const std::vector<std::string>& offered) {
    std::vector<SeedStep> out;
    for (const std::string& id : seeds) {
        if (contains(offered, id)) continue;
        bool planned = false;
        for (const SeedStep& s : out) planned = planned || s.id == id;
        if (planned) continue;
        out.push_back({id, !contains(listed, id)});
    }
    return out;
}

bool parseSeedRecord(const std::string& text, std::vector<std::string>& offered) {
    offered.clear();
    JsonDocument doc;
    if (deserializeJson(doc, text) || !doc["offered"].is<JsonArrayConst>()) return false;
    for (JsonVariantConst v : doc["offered"].as<JsonArrayConst>()) {
        const std::string id = v | "";
        if (isValidProfileId(id) && !contains(offered, id)) offered.push_back(id);
    }
    return true;
}

std::string serializeSeedRecord(const std::vector<std::string>& offered) {
    JsonDocument doc;
    JsonArray list = doc["offered"].to<JsonArray>();
    std::vector<std::string> seen;
    for (const std::string& id : offered) {
        if (contains(seen, id)) continue;
        seen.push_back(id);
        list.add(id);
    }
    std::string out;
    serializeJson(doc, out);
    out.push_back('\n');
    return out;
}

}  // namespace dash
