#include "profile_store.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <algorithm>
#include <cstring>

#include "dashcore/profile.h"
#include "fs_util.h"
#include "generated/seed_profiles.h"

namespace profiles {
namespace {

constexpr int kIndexSchema = 1;
constexpr const char* kRoot = "/profiles";
constexpr const char* kIndexPath = "/profiles/index.json";
constexpr const char* kJournal = "commit.json";
constexpr const char* kStagedSuffix = ".new";
constexpr size_t kCheckCapacity = 64;  // value slots when checking a profile (as app::kSlotCount)

std::string pathOf(const std::string& id, const char* file) {
    return std::string(kRoot) + "/" + id + "/" + file;
}

std::string dirOf(const std::string& id) { return std::string(kRoot) + "/" + id; }

bool validId(const std::string& id) { return dash::isValidProfileId(id); }

bool exists(const std::string& path) { return LittleFS.exists(path.c_str()); }

bool endsWith(const std::string& s, const char* suffix) {
    const size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

std::string baseName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool contains(const std::vector<std::string>& list, const std::string& s) {
    return std::find(list.begin(), list.end(), s) != list.end();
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

// The version of `file` a commit of `files` would leave behind.
std::string effectivePath(const std::string& id, const std::string& file,
                          const std::vector<std::string>& files) {
    return contains(files, file) ? pathOf(id, file.c_str()) + kStagedSuffix : pathOf(id, file.c_str());
}

// Builds the profile as it will be after the commit, to refuse one that cannot load.
bool checkProfile(const std::string& id, const std::vector<std::string>& files,
                  dash::ProfileMeta& meta, std::vector<std::string>& warnings, std::string& err) {
    std::string profileJson;
    std::string mappingJson;
    if (!storage::readFile(effectivePath(id, "profile.json", files).c_str(), profileJson)) {
        err = "profile.json is missing";
        return false;
    }
    if (!storage::readFile(effectivePath(id, "mapping.json", files).c_str(), mappingJson)) {
        err = "mapping.json is missing";
        return false;
    }
    if (!dash::parseProfileMeta(profileJson.data(), profileJson.size(), meta, err)) return false;
    if (meta.id != id) {
        err = "profile.json belongs to profile '" + meta.id + "', not '" + id + "'";
        return false;
    }
    if (meta.name.size() > dash::kMaxProfileNameBytes) {
        err = "the profile name is longer than 64 bytes";
        return false;
    }
    const std::string signalsPath = effectivePath(id, "signals.json", files);
    File signals = LittleFS.open(signalsPath.c_str(), "r");
    if (!signals || signals.isDirectory()) {
        err = "signals.json is missing";
        return false;
    }
    storage::FileSource src(signals);
    dash::ProfileRuntime rt;
    const bool ok = build(profileJson.data(), profileJson.size(), mappingJson.data(), mappingJson.size(),
                          src, {}, kCheckCapacity, rt, err);
    signals.close();
    if (ok) warnings = rt.warnings;
    return ok;
}

// Renames the staged versions of `files` over the current ones. A file without a staged
// version was renamed already (an interrupted commit being finished).
bool applyStaged(const std::string& id, const std::vector<std::string>& files, std::string& err) {
    for (const std::string& f : files) {
        const std::string final = pathOf(id, f.c_str());
        const std::string staged = final + kStagedSuffix;
        if (!exists(staged)) continue;
        if (exists(final) && !LittleFS.remove(final.c_str())) {
            err = "cannot replace " + final;
            return false;
        }
        if (!LittleFS.rename(staged.c_str(), final.c_str())) {
            err = "cannot rename " + staged;
            return false;
        }
    }
    return true;
}

// Removes staged and temporary files of a profile, except the staged versions of `keep`.
void discardStaged(const std::string& id, const std::vector<std::string>& keep) {
    for (const std::string& path : storage::listDir(dirOf(id).c_str())) {
        const std::string name = baseName(path);
        const bool staged = endsWith(name, kStagedSuffix);
        if (!staged && !endsWith(name, ".tmp")) continue;
        if (staged && contains(keep, name.substr(0, name.size() - std::strlen(kStagedSuffix)))) continue;
        LittleFS.remove(path.c_str());
    }
}

bool writeJournal(const std::string& id, const std::vector<std::string>& files) {
    JsonDocument doc;
    JsonArray list = doc["files"].to<JsonArray>();
    for (const std::string& f : files) list.add(f);
    std::string text;
    serializeJson(doc, text);
    return storage::writeFileAtomic(pathOf(id, kJournal).c_str(), text);
}

bool readJournal(const std::string& id, std::vector<std::string>& files) {
    std::string text;
    if (!storage::readFile(pathOf(id, kJournal).c_str(), text)) return false;
    JsonDocument doc;
    if (deserializeJson(doc, text)) return false;
    files.clear();
    for (JsonVariantConst v : doc["files"].as<JsonArrayConst>()) {
        const std::string f = v | "";
        if (dash::isProfileFileName(f)) files.push_back(f);
    }
    return true;
}

// Adds the profile to the index, or updates its name. Leaves `active` alone.
void upsertIndex(Index& idx, const std::string& id, const std::string& name) {
    for (IndexEntry& e : idx.profiles) {
        if (e.id == id) {
            e.name = name;
            return;
        }
    }
    idx.profiles.push_back({id, name});
}

// After a power loss: finishes a commit that wrote its journal, and removes uploads that
// were never committed and profiles that were half deleted.
void recover(Index& idx, std::string& log) {
    bool indexChanged = false;
    std::vector<std::string> journals;  // removed once the index is written
    for (const std::string& dir : storage::listDir(kRoot)) {
        File d = LittleFS.open(dir.c_str(), "r");
        const bool isDir = d && d.isDirectory();
        d.close();
        if (!isDir) continue;
        const std::string id = baseName(dir);
        bool known = false;
        for (const IndexEntry& e : idx.profiles) known = known || e.id == id;

        std::vector<std::string> files;
        if (validId(id) && readJournal(id, files)) {
            std::string err;
            if (applyStaged(id, files, err)) {
                // The commit may have stopped before the index got the profile or its new name.
                dash::ProfileMeta meta;
                std::string text;
                if (storage::readFile(pathOf(id, "profile.json").c_str(), text) &&
                    dash::parseProfileMeta(text.data(), text.size(), meta, err) && meta.id == id) {
                    bool listed = false;
                    for (const IndexEntry& e : idx.profiles) listed = listed || (e.id == id && e.name == meta.name);
                    if (!listed) {
                        upsertIndex(idx, id, meta.name);
                        indexChanged = true;
                    }
                    known = true;
                }
                journals.push_back(pathOf(id, kJournal));
                log += "; finished the interrupted update of profile '" + id + "'";
            } else {
                log += "; profile '" + id + "': " + err;
            }
        }
        if (!known) {
            storage::removeDir(dir.c_str());
            log += "; removed '" + id + "' (upload or delete that did not finish)";
            continue;
        }
        discardStaged(id, {});
    }
    if (indexChanged && !storage::writeFileAtomic(kIndexPath, serializeIndex(idx))) {
        log += "; cannot write index.json";
        return;  // the journals stay: the next start tries again
    }
    for (const std::string& j : journals) LittleFS.remove(j.c_str());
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
    recover(idx, log);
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

bool list(Index& index, std::vector<Summary>& out, std::string& err) {
    out.clear();
    if (!readIndex(index, err)) return false;
    for (const IndexEntry& e : index.profiles) {
        Summary s;
        s.id = e.id;
        s.active = e.id == index.active;
        std::string text;
        std::string why;
        if (!storage::readFile(pathOf(e.id, "profile.json").c_str(), text)) {
            s.problem = "profile.json is missing";
        } else if (!dash::parseProfileSummary(text.data(), text.size(), s.info, why)) {
            s.problem = why;
        }
        if (s.info.meta.name.empty()) s.info.meta.name = e.name.empty() ? e.id : e.name;
        out.push_back(s);
    }
    return true;
}

std::string filePath(const std::string& id, const std::string& file) { return pathOf(id, file.c_str()); }

std::string stagedPath(const std::string& id, const std::string& file) {
    return pathOf(id, file.c_str()) + kStagedSuffix;
}

bool prepareStaging(const std::string& id, std::string& err) {
    if (!validId(id)) {
        err = "invalid profile id '" + id + "'";
        return false;
    }
    if (!storage::makeDirs(dirOf(id).c_str())) {
        err = "cannot create " + dirOf(id);
        return false;
    }
    return true;
}

bool commit(const std::string& id, const std::vector<std::string>& files, CommitResult& result,
            std::string& err) {
    result = CommitResult{};
    if (!validId(id)) {
        err = "invalid profile id '" + id + "'";
        return false;
    }
    for (const std::string& f : files) {
        if (!dash::isProfileFileName(f)) {
            err = "'" + f + "' is not a profile file";
            return false;
        }
        if (!exists(stagedPath(id, f))) {
            err = f + " was not uploaded (or the upload broke off); try again";
            return false;
        }
    }
    Index idx;
    if (!readIndex(idx, err)) return false;
    bool known = false;
    for (const IndexEntry& e : idx.profiles) known = known || e.id == id;
    if (!known && files.empty()) {
        err = "unknown profile '" + id + "'";
        return false;
    }

    dash::ProfileMeta meta;
    if (!checkProfile(id, files, meta, result.warnings, err)) {
        err = "the profile cannot be used: " + err;
        return false;
    }

    discardStaged(id, files);
    if (!files.empty()) {
        if (!writeJournal(id, files)) {
            err = "cannot write the commit journal";
            return false;
        }
        if (!applyStaged(id, files, err)) return false;  // the journal finishes it at the next start
    }
    upsertIndex(idx, id, meta.name);
    if (!storage::writeFileAtomic(kIndexPath, serializeIndex(idx))) {
        err = "cannot write index.json";
        return false;
    }
    LittleFS.remove(pathOf(id, kJournal).c_str());
    result.created = !known;
    return true;
}

bool remove(const std::string& id, std::string& err) {
    Index idx;
    if (!readIndex(idx, err)) return false;
    auto it = std::find_if(idx.profiles.begin(), idx.profiles.end(),
                           [&](const IndexEntry& e) { return e.id == id; });
    if (it == idx.profiles.end()) {
        err = "unknown profile '" + id + "'";
        return false;
    }
    if (idx.active == id) {
        err = "this is the active profile; switch to another profile first";
        return false;
    }
    idx.profiles.erase(it);
    // Index first: a directory that is not in the index is removed at the next start.
    if (!storage::writeFileAtomic(kIndexPath, serializeIndex(idx))) {
        err = "cannot write index.json";
        return false;
    }
    if (!storage::removeDir(dirOf(id).c_str())) {
        err = "cannot remove all files of '" + id + "'; they go at the next start";
        return false;
    }
    return true;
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
