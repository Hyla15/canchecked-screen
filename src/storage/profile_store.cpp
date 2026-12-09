#include "profile_store.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <cstring>

#include "dashcore/profile.h"
#include "fs_util.h"
#include "generated/seed_profiles.h"

namespace profiles {
namespace {

constexpr int kIndexSchema = 1;
constexpr const char* kRoot = "/profiles";
constexpr const char* kIndexPath = "/profiles/index.json";

std::string pathOf(const std::string& id, const char* file) {
    return std::string(kRoot) + "/" + id + "/" + file;
}

bool validId(const std::string& id) {
    if (id.empty() || id.size() > 32) return false;
    for (char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}

const seed::Profile* findSeed(const std::string& id) {
    for (size_t i = 0; i < seed::kProfileCount; ++i) {
        if (id == seed::kProfiles[i].id) return &seed::kProfiles[i];
    }
    return nullptr;
}

const seed::File* seedFile(const seed::Profile& p, const char* name) {
    for (size_t i = 0; i < p.fileCount; ++i) {
        if (std::strcmp(p.files[i].name, name) == 0) return &p.files[i];
    }
    return nullptr;
}

std::string serializeIndex(const Index& idx) {
    JsonDocument doc;
    doc["schema"] = kIndexSchema;
    doc["active"] = idx.active;
    JsonArray list = doc["profiles"].to<JsonArray>();
    for (const IndexEntry& e : idx.profiles) {
        JsonObject o = list.add<JsonObject>();
        o["id"] = e.id;
        o["name"] = e.name;
    }
    std::string out;
    serializeJsonPretty(doc, out);
    out.push_back('\n');
    return out;
}

bool parseIndex(const std::string& text, Index& out, int& schema, std::string& err) {
    JsonDocument doc;
    DeserializationError e = deserializeJson(doc, text);
    if (e) {
        err = std::string("index.json: ") + e.c_str();
        return false;
    }
    schema = doc["schema"] | kIndexSchema;
    out = Index{};
    out.active = doc["active"] | "";
    for (JsonObjectConst o : doc["profiles"].as<JsonArrayConst>()) {
        IndexEntry entry;
        entry.id = o["id"] | "";
        entry.name = o["name"] | "";
        if (validId(entry.id)) out.profiles.push_back(entry);
    }
    return true;
}

bool writeSeed(const seed::Profile& p, std::string& err) {
    const std::string dir = std::string(kRoot) + "/" + p.id;
    if (!storage::makeDirs(dir.c_str())) {
        err = "cannot create " + dir;
        return false;
    }
    for (size_t i = 0; i < p.fileCount; ++i) {
        const seed::File& f = p.files[i];
        const std::string path = pathOf(p.id, f.name);
        if (!storage::writeFileAtomic(path.c_str(), f.data, f.size)) {
            err = "cannot write " + path;
            return false;
        }
    }
    return true;
}

std::string seedName(const seed::Profile& p) {
    const seed::File* f = seedFile(p, "profile.json");
    dash::ProfileMeta meta;
    std::string err;
    if (f && dash::parseProfileMeta(reinterpret_cast<const char*>(f->data), f->size, meta, err)) {
        return meta.name;
    }
    return p.id;
}

bool build(const char* profileJson, size_t profileLen, const char* mappingJson, size_t mappingLen,
           dash::ByteSource& signals, const std::vector<dash::ValueSource>& extra,
           size_t capacity, dash::ProfileRuntime& out, std::string& err) {
    dash::ProfileMeta meta;
    if (!dash::parseProfileMeta(profileJson, profileLen, meta, err)) return false;
    dash::ProfileMapping mapping;
    std::vector<std::string> mappingWarnings;
    if (!dash::parseMapping(mappingJson, mappingLen, mapping, mappingWarnings, err)) return false;
    if (!dash::buildRuntime(mapping, signals, extra, capacity, out, err)) return false;
    out.meta = meta;
    out.warnings.insert(out.warnings.begin(), mappingWarnings.begin(), mappingWarnings.end());
    return true;
}

}  // namespace

bool ensureSeeded(std::string& log) {
    if (!LittleFS.exists(kIndexPath)) {
        if (!storage::makeDirs(kRoot)) {
            log = "cannot create /profiles";
            return false;
        }
        Index idx;
        idx.active = seed::kDefaultProfile;
        for (size_t i = 0; i < seed::kProfileCount; ++i) {
            const seed::Profile& p = seed::kProfiles[i];
            std::string err;
            if (!writeSeed(p, err)) {
                log = err;
                return false;
            }
            idx.profiles.push_back({p.id, seedName(p)});
        }
        if (!storage::writeFileAtomic(kIndexPath, serializeIndex(idx))) {
            log = "cannot write index.json";
            return false;
        }
        log = std::string("seed profiles written, active: ") + idx.active;
        return true;
    }

    std::string text;
    std::string err;
    Index idx;
    int schema = 0;
    if (!storage::readFile(kIndexPath, text) || !parseIndex(text, idx, schema, err)) {
        log = "index.json unreadable (" + err + "); built-in profile will be used";
        return true;
    }
    if (schema > kIndexSchema) {
        log = "index.json is from newer firmware (schema " + std::to_string(schema) +
              "); built-in profile will be used";
        return true;
    }
    // Migrations from older schema versions go here (none yet: schema 1 is the first).
    log = "active profile: " + idx.active;
    return true;
}

bool readIndex(Index& out, std::string& err) {
    std::string text;
    if (!storage::readFile(kIndexPath, text)) {
        err = "no /profiles/index.json";
        return false;
    }
    int schema = 0;
    if (!parseIndex(text, out, schema, err)) return false;
    if (schema > kIndexSchema) {
        err = "index.json is from newer firmware";
        return false;
    }
    return true;
}

bool setActive(const std::string& id, std::string& err) {
    Index idx;
    if (!readIndex(idx, err)) return false;
    bool known = false;
    for (const IndexEntry& e : idx.profiles) known = known || e.id == id;
    if (!known) {
        err = "unknown profile '" + id + "'";
        return false;
    }
    idx.active = id;
    if (!storage::writeFileAtomic(kIndexPath, serializeIndex(idx))) {
        err = "cannot write index.json";
        return false;
    }
    return true;
}

bool loadActive(const std::vector<dash::ValueSource>& extra, size_t capacity,
                dash::ProfileRuntime& out, LoadResult& result, std::string& err) {
    result = LoadResult{};
    Index idx;
    std::string problem;
    if (readIndex(idx, problem)) {
        if (!validId(idx.active)) {
            problem = "no valid active profile in index.json";
        } else {
            std::string profileJson;
            std::string mappingJson;
            const std::string signalsPath = pathOf(idx.active, "signals.json");
            File signals;
            if (LittleFS.exists(signalsPath.c_str())) signals = LittleFS.open(signalsPath.c_str(), "r");
            if (!storage::readFile(pathOf(idx.active, "profile.json").c_str(), profileJson) ||
                !storage::readFile(pathOf(idx.active, "mapping.json").c_str(), mappingJson) ||
                !signals) {
                problem = "files of profile '" + idx.active + "' are missing";
            } else {
                storage::FileSource src(signals);
                bool ok = build(profileJson.data(), profileJson.size(), mappingJson.data(),
                                mappingJson.size(), src, extra, capacity, out, problem);
                signals.close();
                if (ok) return true;
                problem = "profile '" + idx.active + "': " + problem;
            }
        }
    }

    // Fall back to the built-in copy, so the dashboard keeps working.
    const seed::Profile* sp = findSeed(idx.active);
    if (sp == nullptr) sp = &seed::kProfiles[0];
    result.fromSeed = true;
    result.problem = problem;
    const seed::File* pf = seedFile(*sp, "profile.json");
    const seed::File* mf = seedFile(*sp, "mapping.json");
    const seed::File* sf = seedFile(*sp, "signals.json");
    if (!pf || !mf || !sf) {
        err = "built-in profile incomplete";
        return false;
    }
    dash::MemorySource src(reinterpret_cast<const char*>(sf->data), sf->size);
    return build(reinterpret_cast<const char*>(pf->data), pf->size,
                 reinterpret_cast<const char*>(mf->data), mf->size, src, extra, capacity, out,
                 err);
}

bool setCanSettings(uint32_t bitrate, bool autoBitrate, std::string& err) {
    Index idx;
    if (!readIndex(idx, err)) return false;
    const std::string path = pathOf(idx.active, "profile.json");
    std::string text;
    if (!storage::readFile(path.c_str(), text)) {
        err = "cannot read " + path;
        return false;
    }
    std::string updated;
    // No clock yet (NTP arrives with WiFi in phase 3): updatedAt stays as it is.
    if (!dash::updateProfileCan(text, bitrate, autoBitrate, nullptr, updated, err)) return false;
    if (!storage::writeFileAtomic(path.c_str(), updated)) {
        err = "cannot write " + path;
        return false;
    }
    return true;
}

}  // namespace profiles
