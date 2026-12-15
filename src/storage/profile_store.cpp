#include "profile_store.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

#include <algorithm>
#include <cstring>

#include "dashcore/profile.h"
#include "dashcore/seed_record.h"
#include "fs_util.h"
#include "generated/seed_profiles.h"

namespace profiles {
namespace {

constexpr int kIndexSchema = 1;
constexpr const char* kRoot = "/profiles";
constexpr const char* kIndexPath = "/profiles/index.json";
constexpr const char* kBuiltinsPath = "/profiles/builtins.json";  // dash::parseSeedRecord
constexpr const char* kJournal = "commit.json";
constexpr const char* kStagedSuffix = ".new";
constexpr size_t kCheckCapacity = 64;  // value slots when checking a profile (as app::kSlotCount)

std::string pathOf(const std::string& id, const char* file) {
    return std::string(kRoot) + "/" + id + "/" + file;
}

std::string dirOf(const std::string& id) { return std::string(kRoot) + "/" + id; }

bool validId(const std::string& id) { return dash::isValidProfileId(id); }

// Every message that can reach the page is a whole sentence, like the other API errors;
// the details of a check in dashcore ("signals.json: no messages") go in brackets.
constexpr const char* kBadId = "A profile id uses a to z, 0 to 9, _ and -, at most 32 characters.";
constexpr const char* kListNotSaved = "The profile list could not be saved.";

std::string noSuchProfile(const std::string& id) { return "There is no profile '" + id + "'."; }

bool inIndex(const Index& idx, const std::string& id) {
    for (const IndexEntry& e : idx.profiles) {
        if (e.id == id) return true;
    }
    return false;
}

std::string cannotUse(const std::string& why) { return "The profile cannot be used (" + why + ")."; }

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
        err = std::string("The profile list cannot be read (index.json: ") + e.c_str() + ").";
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
        err = "Cannot create " + dir + ".";
        return false;
    }
    for (size_t i = 0; i < p.fileCount; ++i) {
        const seed::File& f = p.files[i];
        const std::string path = pathOf(p.id, f.name);
        if (!storage::writeFileAtomic(path.c_str(), f.data, f.size)) {
            err = "Cannot write " + path + ".";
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

std::vector<std::string> seedIds() {
    std::vector<std::string> out;
    for (size_t i = 0; i < seed::kProfileCount; ++i) out.push_back(seed::kProfiles[i].id);
    return out;
}

// The built-in profiles this dashboard was given. A record that is there but cannot be read
// counts as all of them: a profile the user deleted must not come back by itself.
std::vector<std::string> readOffered() {
    std::string text;
    std::vector<std::string> offered;
    if (storage::readFile(kBuiltinsPath, text) && !dash::parseSeedRecord(text, offered)) return seedIds();
    return offered;
}

bool writeOffered(const std::vector<std::string>& offered) {
    return storage::writeFileAtomic(kBuiltinsPath, dash::serializeSeedRecord(offered));
}

size_t seedBytes(const seed::Profile& p) {
    size_t n = 0;
    for (size_t i = 0; i < p.fileCount; ++i) n += p.files[i].size;
    return n;
}

bool roomFor(const seed::Profile& p) { return seedBytes(p) + storage::kSpareBytes <= storage::freeBytes(); }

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
        err = "The profile has no profile.json.";
        return false;
    }
    if (!storage::readFile(effectivePath(id, "mapping.json", files).c_str(), mappingJson)) {
        err = "The profile has no mapping.json.";
        return false;
    }
    std::string why;
    if (!dash::parseProfileMeta(profileJson.data(), profileJson.size(), meta, why)) {
        err = cannotUse(why);
        return false;
    }
    if (meta.id != id) {
        err = "This profile.json is for profile '" + meta.id + "', not '" + id + "'.";
        return false;
    }
    if (meta.name.size() > dash::kMaxProfileNameBytes) {
        err = "The profile name is longer than 64 bytes.";
        return false;
    }
    const std::string signalsPath = effectivePath(id, "signals.json", files);
    File signals = LittleFS.open(signalsPath.c_str(), "r");
    if (!signals || signals.isDirectory()) {
        err = "The profile has no signals.json.";
        return false;
    }
    storage::FileSource src(signals);
    dash::ProfileRuntime rt;
    const bool ok = build(profileJson.data(), profileJson.size(), mappingJson.data(), mappingJson.size(),
                          src, {}, kCheckCapacity, rt, why);
    signals.close();
    if (ok) warnings = rt.warnings;
    else err = cannotUse(why);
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
            err = "Cannot replace " + final + ".";
            return false;
        }
        if (!LittleFS.rename(staged.c_str(), final.c_str())) {
            err = "Cannot rename " + staged + ".";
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
        bool known = inIndex(idx, id);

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

// Adds the seeds this firmware has and the dashboard has never been given (see
// dash::planSeeds): their files first, then the index, then the record. A power loss in
// between leaves a directory that is not in the index (recover() removes it and the next start
// adds the seed again) or a listed seed that is not recorded yet (recorded the next time).
void addNewSeeds(Index& idx, std::string& log) {
    std::vector<std::string> listed;
    for (const IndexEntry& e : idx.profiles) listed.push_back(e.id);
    std::vector<std::string> offered = readOffered();
    const std::vector<dash::SeedStep> steps = dash::planSeeds(seedIds(), listed, offered);
    if (steps.empty()) return;

    std::vector<std::string> done;
    std::string added;
    for (const dash::SeedStep& step : steps) {
        const seed::Profile* p = findSeed(step.id);
        if (step.write && p != nullptr && !roomFor(*p)) {
            // Recorded, so it is not tried at every start; the Profiles tab can add it.
            log += "; built-in profile '" + step.id + "' not added: not enough room";
            done.push_back(step.id);
            continue;
        }
        if (step.write) {
            std::string err;
            if (p == nullptr || !writeSeed(*p, err)) {
                log += "; built-in profile '" + step.id + "' not added: " + err;
                storage::removeDir(dirOf(step.id).c_str());
                continue;  // tried again at the next start
            }
            upsertIndex(idx, step.id, seedName(*p));
            added += (added.empty() ? "" : ", ") + step.id;
        }
        done.push_back(step.id);
    }
    if (!added.empty()) {
        if (!storage::writeFileAtomic(kIndexPath, serializeIndex(idx))) {
            log += "; cannot write index.json, built-in profiles not added";
            return;  // their directories go at the next start, and they are added again
        }
        log += "; added built-in profiles: " + added;
    }
    offered.insert(offered.end(), done.begin(), done.end());
    if (!writeOffered(offered)) log += "; cannot write builtins.json";
}

}  // namespace

bool ensureSeeded(std::string& log) {
    if (!LittleFS.exists(kIndexPath)) {
        if (!storage::makeDirs(kRoot)) {
            log = "cannot create /profiles";
            return false;
        }
        // The default profile first; the other seeds are added as for a dashboard that has
        // profiles already, so a seed that does not fit does not stop the start.
        const seed::Profile& first = seed::kProfiles[0];
        std::string err;
        if (!writeSeed(first, err)) {
            log = err;
            return false;
        }
        Index idx;
        idx.active = first.id;
        idx.profiles.push_back({first.id, seedName(first)});
        if (!storage::writeFileAtomic(kIndexPath, serializeIndex(idx))) {
            log = "cannot write index.json";
            return false;
        }
        LittleFS.remove(kBuiltinsPath);  // a record without an index is from another life
        log = std::string("seed profile written, active: ") + idx.active;
        addNewSeeds(idx, log);
        return true;
    }

    std::string text;
    std::string err;
    Index idx;
    int schema = 0;
    if (!storage::readFile(kIndexPath, text) || !parseIndex(text, idx, schema, err)) {
        log = err + " The built-in profile is used.";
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
    addNewSeeds(idx, log);
    return true;
}

bool readIndex(Index& out, std::string& err) {
    std::string text;
    if (!storage::readFile(kIndexPath, text)) {
        err = "The profile list (/profiles/index.json) is missing.";
        return false;
    }
    int schema = 0;
    if (!parseIndex(text, out, schema, err)) return false;
    if (schema > kIndexSchema) {
        err = "The profile list was written by newer firmware.";
        return false;
    }
    return true;
}

bool setActive(const std::string& id, std::string& err) {
    Index idx;
    if (!readIndex(idx, err)) return false;
    const bool known = inIndex(idx, id);
    if (!known) {
        err = noSuchProfile(id);
        return false;
    }
    idx.active = id;
    if (!storage::writeFileAtomic(kIndexPath, serializeIndex(idx))) {
        err = kListNotSaved;
        return false;
    }
    return true;
}

bool loadActive(const std::vector<dash::ValueSource>& extra, size_t capacity,
                dash::ProfileRuntime& out, LoadResult& result, std::string& err, bool builtInOnly) {
    result = LoadResult{};
    Index idx;
    std::string problem;
    if (readIndex(idx, problem)) {
        if (builtInOnly) {
            problem = "Safe mode: the stored profile is not used.";
        } else if (!validId(idx.active)) {
            problem = "The profile list names no valid active profile.";
        } else {
            std::string profileJson;
            std::string mappingJson;
            const std::string signalsPath = pathOf(idx.active, "signals.json");
            File signals;
            if (LittleFS.exists(signalsPath.c_str())) signals = LittleFS.open(signalsPath.c_str(), "r");
            if (!storage::readFile(pathOf(idx.active, "profile.json").c_str(), profileJson) ||
                !storage::readFile(pathOf(idx.active, "mapping.json").c_str(), mappingJson) ||
                !signals) {
                problem = "Files of profile '" + idx.active + "' are missing.";
            } else {
                storage::FileSource src(signals);
                bool ok = build(profileJson.data(), profileJson.size(), mappingJson.data(),
                                mappingJson.size(), src, extra, capacity, out, problem);
                signals.close();
                if (ok) return true;
                problem = "Profile '" + idx.active + "' cannot be used (" + problem + ").";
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
        err = "The built-in profile is incomplete.";
        return false;
    }
    dash::MemorySource src(reinterpret_cast<const char*>(sf->data), sf->size);
    std::string why;
    if (build(reinterpret_cast<const char*>(pf->data), pf->size,
              reinterpret_cast<const char*>(mf->data), mf->size, src, extra, capacity, out, why)) {
        return true;
    }
    err = "The built-in profile cannot be used (" + why + ").";
    return false;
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
            s.problem = "Its profile.json is missing.";
        } else if (!dash::parseProfileSummary(text.data(), text.size(), s.info, why)) {
            s.problem = "Its profile.json cannot be read (" + why + ").";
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
        err = kBadId;
        return false;
    }
    if (!storage::makeDirs(dirOf(id).c_str())) {
        err = "Cannot create " + dirOf(id) + ".";
        return false;
    }
    return true;
}

bool commit(const std::string& id, const std::vector<std::string>& files, CommitResult& result,
            std::string& err) {
    result = CommitResult{};
    if (!validId(id)) {
        err = kBadId;
        return false;
    }
    for (const std::string& f : files) {
        if (!dash::isProfileFileName(f)) {
            err = "'" + f + "' is not a profile file.";
            return false;
        }
        if (!exists(stagedPath(id, f))) {
            err = f + " was not uploaded (or the upload broke off). Try again.";
            return false;
        }
    }
    Index idx;
    if (!readIndex(idx, err)) return false;
    const bool known = inIndex(idx, id);
    if (!known && files.empty()) {
        err = noSuchProfile(id);
        return false;
    }

    dash::ProfileMeta meta;
    if (!checkProfile(id, files, meta, result.warnings, err)) return false;

    discardStaged(id, files);
    if (!files.empty()) {
        if (!writeJournal(id, files)) {
            err = "Cannot write the commit journal; nothing was changed.";
            return false;
        }
        if (!applyStaged(id, files, err)) return false;  // the journal finishes it at the next start
    }
    upsertIndex(idx, id, meta.name);
    if (!storage::writeFileAtomic(kIndexPath, serializeIndex(idx))) {
        err = "The profile list could not be saved; the dashboard finishes the change at its next start.";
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
        err = noSuchProfile(id);
        return false;
    }
    if (idx.active == id) {
        err = "This is the active profile. Switch to another profile first.";
        return false;
    }
    idx.profiles.erase(it);
    // Index first: a directory that is not in the index is removed at the next start.
    if (!storage::writeFileAtomic(kIndexPath, serializeIndex(idx))) {
        err = kListNotSaved;
        return false;
    }
    if (!storage::removeDir(dirOf(id).c_str())) {
        err = "Not all files of '" + id + "' could be removed; they go at the next start.";
        return false;
    }
    return true;
}

bool builtins(std::vector<Builtin>& out, std::string& err) {
    out.clear();
    Index idx;
    if (!readIndex(idx, err)) return false;
    for (size_t i = 0; i < seed::kProfileCount; ++i) {
        const seed::Profile& p = seed::kProfiles[i];
        out.push_back({p.id, seedName(p), inIndex(idx, p.id)});
    }
    return true;
}

bool addBuiltin(const std::string& id, CommitResult& result, std::string& err) {
    const seed::Profile* p = findSeed(id);
    if (p == nullptr) {
        err = "There is no built-in profile '" + id + "'.";
        return false;
    }
    Index idx;
    if (!readIndex(idx, err)) return false;
    if (inIndex(idx, id)) {
        err = "A profile '" + id + "' is in the list already.";
        return false;
    }
    if (!roomFor(*p)) {
        err = "Not enough room on the dashboard (" + std::to_string(storage::freeBytes() / 1024) +
              " KB free). Delete a background or a profile you no longer use.";
        return false;
    }
    if (!prepareStaging(id, err)) return false;
    std::vector<std::string> files;
    for (size_t i = 0; i < p->fileCount; ++i) {
        const seed::File& f = p->files[i];
        if (!storage::writeFileAtomic(stagedPath(id, f.name).c_str(), f.data, f.size)) {
            discardStaged(id, {});
            err = "The dashboard's storage is full.";
            return false;
        }
        files.push_back(f.name);
    }
    if (!commit(id, files, result, err)) return false;
    std::vector<std::string> offered = readOffered();
    offered.push_back(id);
    writeOffered(offered);  // it is in the index now; a missing record entry changes nothing
    return true;
}

bool setCanSettings(uint32_t bitrate, bool autoBitrate, std::string& err) {
    Index idx;
    if (!readIndex(idx, err)) return false;
    const std::string path = pathOf(idx.active, "profile.json");
    std::string text;
    if (!storage::readFile(path.c_str(), text)) {
        err = "Cannot read " + path + ".";
        return false;
    }
    std::string updated;
    std::string why;
    // No clock yet (NTP arrives with WiFi in phase 3): updatedAt stays as it is.
    if (!dash::updateProfileCan(text, bitrate, autoBitrate, nullptr, updated, why)) {
        err = "The CAN settings cannot be stored in the profile (" + why + ").";
        return false;
    }
    if (!storage::writeFileAtomic(path.c_str(), updated)) {
        err = "Cannot write " + path + ".";
        return false;
    }
    return true;
}

}  // namespace profiles
